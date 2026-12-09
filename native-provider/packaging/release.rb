# Installer and restoration entry point. Uses only the pinned OS's system tools.
require 'json'
require 'digest'
require 'fileutils'
require 'find'
require 'tmpdir'
require 'etc'
require 'open3'
require 'fiddle/import'

M = JSON.parse(File.binread(File.join(__dir__, 'manifest.json')))
SUPPORT = '/Library/Application Support/ApolloUSBResearch'
STATE = '/Library/Application Support/ApolloUSB-0.5.8'
KEXT = '/Library/Extensions/UAD2System.kext'
PROVIDER = '/Library/Extensions/UADUSBProvider.kext'
ENGINE = '/Library/Application Support/Universal Audio/Apollo/UA Mixer Engine.app'
DAEMON = '/Library/LaunchDaemons/local.research.ApolloUSBBoot.plist'
AGENT = '/Library/LaunchAgents/local.research.UADTwinMixer.plist'
STOCK_LABEL = 'com.uaudio.ua_mixer_engine'
TARGETS = [KEXT, PROVIDER, SUPPORT, DAEMON, AGENT].freeze
CODESIGN = '/usr/bin/codesign'

def run(*args)
  raise "Failed: #{args.inspect}" unless system(*args)
end

def capture(*args)
  out, err, status = Open3.capture3(*args)
  raise "#{args.first}: #{err}" unless status.success?
  out
end

def digest(file)
  Digest::SHA256.file(file).hexdigest
end

def pinned(file, sha)
  raise "Unknown or missing file: #{file}" unless File.file?(file) && !File.symlink?(file) && digest(file) == sha
end

def exists?(p)
  File.exist?(p) || File.symlink?(p)
end

def copy(src, dst)
  FileUtils.mkdir_p(File.dirname(dst))
  run('/usr/bin/ditto', '--noextattr', '--noacl', '--norsrc', src, dst)
end

# Closed inventory, including all directory names and literal link destinations.
def tree(path)
  raise "Missing component: #{path}" unless exists?(path)
  result = {}
  Find.find(path) do |p|
    st = File.lstat(p)
    rel = p == path ? '.' : p.delete_prefix(path + '/')
    result[rel] = case st.ftype
    when 'directory' then ['d']
    when 'link' then ['l', File.readlink(p)]
    when 'file' then ['f', digest(p)]
    else raise "Special file: #{p}"
    end
  end
  result
end

def verify_tree(path, expected)
  actual = tree(path)
  return if actual == expected
  key = (actual.keys | expected.keys).find { |k| actual[k] != expected[k] }
  raise "Component differs at #{path}/#{key}"
end

def signcheck(path)
  run(CODESIGN, '--verify', '--strict', '--deep', path)
end

module Rename
  extend Fiddle::Importer
  dlload '/usr/lib/libSystem.B.dylib'
  extern 'int renamex_np(const char*, const char*, unsigned int)'
end

def exchange(a,b)
  raise SystemCallError.new('atomic kext exchange', Fiddle.last_error) unless Rename.renamex_np(a,b,2).zero?
end

def patch_engine(app, work)
  path = app + '/Contents/MacOS/UA Mixer Engine'
  image = File.binread(path)
  recipe = M.fetch('mixer_patch')
  offset, size = recipe.values_at('arm64_offset','arm64_size')
  slice = image.byteslice(offset,size)
  raise 'Unexpected arm64 slice' unless Digest::SHA256.hexdigest(slice) == recipe.fetch('arm64_sha256')
  recipe.fetch('edits').each do |at, before, after|
    old = before.pack('V*')
    raise "Unrecognized Mixer Engine instruction at #{at}" unless slice.byteslice(at,old.size) == old
    slice[at,old.size] = after.pack('V*')
  end
  ent = work + '/entitlements.plist'
  File.binwrite(ent, capture(CODESIGN, '-d', '--entitlements', '-', '--xml', app))
  File.binwrite(path,slice)
  run(CODESIGN, '--force', '--sign', '-', '--timestamp=none', '--preserve-metadata=identifier,flags',
      '--entitlements', ent, app)
end

def patch_driver(bundle)
  p = bundle + '/Contents/Info.plist'
  data = File.binread(p)
  M.fetch('kext_plist_insertions').each do |anchor, addition|
    raise 'Unexpected driver plist layout' unless data.scan(anchor).size == 1
    data = data.sub(anchor) { addition + anchor }
  end
  File.binwrite(p,data)
  run(CODESIGN, '--force', '--sign', '-', '--timestamp=none', bundle)
end

class Deployment
  def initialize(root, offline)
    @root, @offline = root, offline
    @state = at(STATE)
    @kit = File.join(__dir__, 'kit')
    @uid = offline ? Process.uid : File.stat('/dev/console').uid
    @bundle = File.directory?(File.join(@kit,'private'))
  end

  def at(path)
    @root + path
  end

  def job
    "gui/#{@uid}/#{STOCK_LABEL}"
  end

  def stock_disabled?
    return File.exist?(at('/disabled-for-test')) if @offline
    data = capture('/bin/launchctl','print-disabled',"gui/#{@uid}")
    data.match?(/^\s*"com\.uaudio\.ua_mixer_engine"\s*=>\s*disabled\s*$/)
  end

  def stock_policy(disabled)
    return if stock_disabled? == disabled
    if @offline
      p = at('/disabled-for-test')
      disabled ? File.write(p,'') : File.unlink(p)
    else
      run('/bin/launchctl', disabled ? 'disable' : 'enable', job)
    end
    raise 'Could not restore launchd policy' unless stock_disabled? == disabled
  end

  def host
    c = M.fetch('compatibility')
    raise 'Requires native arm64' unless capture('/usr/bin/uname','-m').strip == c['architecture']
    raise 'Unverified Mac model' unless capture('/usr/sbin/sysctl','-n','hw.model').strip == c['model']
    raise 'Unverified macOS build' unless capture('/usr/bin/sw_vers','-buildVersion').strip == c['build']
    return if @offline
    raise 'Run from a logged-in Aqua account' unless @uid.positive?
    raise 'Configure the verified SIP policy in Recovery first' unless capture('/usr/bin/csrutil','status').include?('status: disabled')
    raise 'Quit Logic Pro and UAD Console first' if ['Logic Pro','UAD Console'].any? { |n| system('/usr/bin/pgrep','-x',n,out:File::NULL) }
  end

  def prerequisites
    M.fetch('prerequisites').each { |p,hash| pinned(at(p), hash) }
    M.fetch('signed_prerequisites').each { |p| signcheck(at(p)) }
    verify_tree(at(ENGINE), M.fetch('sources').fetch('engine'))
  end

  def prepare(dir)
    out = dir + '/new'
    FileUtils.mkdir_p(out)
    root = out + SUPPORT
    copy(@kit + '/common', out)
    File.write(root + '/login.uid', "#{@uid}\n")
    driver = out + KEXT
    engine = root + '/UA Mixer Engine.app'
    if @bundle
      copy(@kit + '/private/UAD2System.kext', driver)
      copy(@kit + '/private/UA Mixer Engine.app', engine)
    else
      copy(at(KEXT),driver)
      copy(at(ENGINE),engine)
      verify_tree(driver, M['sources']['driver'])
      verify_tree(engine, M['sources']['engine'])
      signcheck(driver)
      signcheck(engine)
      patch_driver(driver)
      patch_engine(engine,dir)
    end
    M.fetch('firmware').each do |name,sha|
      sources = if @bundle
        [@kit + '/private/Firmware/' + name]
      else
        ['/Library/Application Support/Universal Audio/Firmware',
         '/Library/Application Support/Universal Audio/Firmware/UAD-2',
         '/Library/Application Support/ApolloUSB-Firmware'].map { |d| at(d) + '/' + name }
      end
      input = sources.find { |p| exists?(p) }
      raise "Supply verified #{name} in /Library/Application Support/ApolloUSB-Firmware" unless input
      pinned(input,sha)
      target = root + '/Startup/Firmware/' + name
      copy(input,target)
      pinned(target,sha)
    end
    pinned(root + '/Startup/apollo-usb-boot',M.fetch('startup_sha256'))
    run(root + '/Startup/apollo-usb-boot','--check-images',root + '/Startup/Firmware')
    TARGETS.each { |key| check_component(out,key,true) }
    M.fetch('signed_results').each { |p| signcheck(out + p) }
  end

  def check_component(base,key,normalize=false)
    path = base + key
    expected = M.fetch('installed').fetch(key).dup
    expected['login.uid'] = ['f',Digest::SHA256.hexdigest("#{@uid}\n")] if key == SUPPORT
    verify_tree(path,expected)
    expected.each do |rel,entry|
      p = rel == '.' ? path : File.join(path,rel)
      st = File.lstat(p)
      if !st.symlink?
        mode = M.fetch('permissions').fetch(key).fetch(rel)
        File.chmod(mode,p) if normalize
        raise "Incorrect mode: #{p}" unless (File.stat(p).mode & 07777) == mode
      end
      if !@offline && normalize
        File.lchown(0,0,p)
      elsif !@offline && (st.uid != 0 || st.gid != 0)
        raise "Incorrect owner: #{p}"
      end
    end
  end

  def fresh
    verify_tree(at(KEXT), M['sources']['driver'])
    signcheck(at(KEXT))
    (TARGETS - [KEXT]).each { |k| raise "Existing unmanaged installation: #{k}" if exists?(at(k)) }
    legacy = File.join(Etc.getpwuid(@uid).dir, 'Library/LaunchAgents', File.basename(AGENT))
    raise 'Existing per-user research mixer agent' if !@offline && exists?(legacy)
    unless @offline
      ['system', "gui/#{@uid}"].zip([File.basename(DAEMON,'.plist'),File.basename(AGENT,'.plist')]).each do |domain,label|
        overrides = capture('/bin/launchctl','print-disabled',domain)
        raise "Enable #{label} before installing" if overrides.match?(/^\s*"#{Regexp.escape(label)}"\s*=>\s*disabled\s*$/)
        raise "Existing unmanaged job #{label}" if system('/bin/launchctl','print',"#{domain}/#{label}",out:File::NULL,err:File::NULL)
      end
    end
    raise 'Remove the legacy probe HAL before installation' if exists?(at('/Library/Audio/Plug-Ins/HAL/ApolloUSBProbe.driver'))
    TARGETS.each do |k|
      parent = File.dirname(at(k))
      st = File.stat(parent)
      raise "Unsafe target directory: #{parent}" unless File.realpath(parent) == parent &&
        (@offline || (st.uid == 0 && (st.mode & 0022).zero?))
    end
  end

  def load_state
    raise 'Unrecognized or redirected rollback directory' unless File.directory?(@state) &&
      File.realpath(@state) == @state && File.stat(@state).uid == Process.euid &&
      (File.stat(@state).mode & 0777) == 0700
    state = JSON.parse(File.read(@state + '/state.json'))
    @uid = state.fetch('uid')
    state
  end

  def verify
    state = load_state
    raise 'Installation incomplete; run rollback' unless File.file?(@state + '/complete')
    prerequisites
    TARGETS.each { |k| check_component(@root,k) }
    M.fetch('signed_results').each { |p| signcheck(at(p)) }
    verify_tree(@state + '/new' + KEXT,M['sources']['driver'])
    signcheck(@state + '/new' + KEXT)
    pinned(@state + '/release.rb', M.fetch('manager_sha256'))
    raise 'Stock mixer login override missing' unless stock_disabled?
    puts "Verified installed release, login account #{state['uid']} and original driver backup."
  end

  def install
    host
    if exists?(@state)
      pinned(@state + '/manifest.json',digest(__dir__ + '/manifest.json'))
      verify
      return
    end
    prerequisites
    fresh
    Dir.mktmpdir('.apollo-usb-',File.dirname(@state)) do |tmp|
      prepare(tmp)
      copy(__FILE__,tmp + '/release.rb')
      copy(__dir__ + '/manifest.json',tmp + '/manifest.json')
      File.write(tmp + '/state.json', JSON.generate('uid'=>@uid, 'was_disabled'=>stock_disabled?))
      # Publish the verified rollback program and journal before the first mutation.
      raise 'Rollback destination already exists' if exists?(@state)
      # Atomic publication with the original temporary name kept for mktmpdir cleanup.
      File.rename(tmp,@state)
      Dir.mkdir(tmp,0700)
      begin
        verify_tree(at(KEXT), M['sources']['driver'])
        exchange(at(KEXT), @state + '/new' + KEXT)
        (TARGETS - [KEXT]).each do |k|
          raise "Unexpected destination: #{k}" if exists?(at(k))
          File.rename(@state + '/new' + k,at(k))
        end
        stock_policy(true)
        File.write(@state + '/complete','0.5.8')
        verify
      rescue => error
        warn error.message
        rollback
        raise
      end
    end
  end

  def rollback
    state = load_state
    stage = @state + '/new'
    # Validate every affected path before removing anything. A swap leaves the
    # original (including ownership, ACLs and xattrs) on the other side of it.
    swapped = tree(at(KEXT)) == M['installed'][KEXT]
    verify_tree(at(KEXT),swapped ? M['installed'][KEXT] : M['sources']['driver'])
    verify_tree(stage + KEXT,swapped ? M['sources']['driver'] : M['installed'][KEXT])
    active = (TARGETS - [KEXT]).select { |k| exists?(at(k)) }
    active.each { |k| check_component(@root,k) }
    unless @offline
      ['Logic Pro', 'UAD Console'].each { |n| raise "Quit #{n} first" if system('/usr/bin/pgrep','-x',n,out:File::NULL) }
      ["gui/#{@uid}/local.research.UADTwinMixer",'system/local.research.ApolloUSBBoot'].each do |label|
        run('/bin/launchctl','bootout',label) if system('/bin/launchctl','print',label,out:File::NULL,err:File::NULL)
      end
    end
    stock_policy(state.fetch('was_disabled'))
    active.reverse_each { |k| File.rename(at(k),stage + k) }
    exchange(at(KEXT), stage + KEXT) if swapped
    verify_tree(at(KEXT),M['sources']['driver'])
    signcheck(at(KEXT))
    unless @offline
      %w[a b].each do |variant|
        receipt = "local.research.apollousb.#{variant}"
        if system('/usr/sbin/pkgutil','--pkg-info',receipt,out:File::NULL,err:File::NULL)
          run('/usr/sbin/pkgutil','--forget',receipt)
        end
      end
    end
    FileUtils.remove_entry(@state)
    puts 'Restored original UAD2System and stock login configuration. Submit the restored kext and restart.'
  end
end

if $PROGRAM_NAME == __FILE__
  begin
    action = ARGV.shift
    offline = ARGV.length == 2 && ARGV.first == '--offline-root'
    root = offline ? File.realpath(ARGV.last) : ''
    raise 'Invalid invocation' unless %w[install verify rollback].include?(action) && (offline || ARGV.empty?)
    raise 'Offline tests must use an unprivileged disposable root' if offline && (root == '/' || Process.euid.zero?)
    raise 'Administrator privileges required' if !offline && !Process.euid.zero?
    # Serialize install/verify/rollback without leaving a writable lockfile.
    parent = root + '/Library/Application Support'
    File.open(parent) do |lock|
      raise 'Another deployment is active' unless lock.flock(File::LOCK_EX | File::LOCK_NB)
      Deployment.new(root,offline).public_send(action)
    end
  rescue => error
    warn "ApolloUSB 0.5.8: #{error.message}"
    exit 1
  end
end
