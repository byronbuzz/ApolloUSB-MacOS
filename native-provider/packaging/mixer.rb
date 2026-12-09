# Aqua LaunchAgent. Preserve the verified listener handoff and gain guard.
require 'etc'
require 'fileutils'
require 'fiddle/import'
require 'rexml/document'
require 'tempfile'

ROOT = '/Library/Application Support/ApolloUSBResearch'
APP = ROOT + '/UA Mixer Engine.app/Contents/MacOS/UA Mixer Engine'
STOCK = '/Library/Application Support/Universal Audio/Apollo/UA Mixer Engine.app/Contents/MacOS/UA Mixer Engine'
CONSOLE = '/Applications/Universal Audio/UAD Console.app'

module ProcInfo
  extend Fiddle::Importer
  dlload '/usr/lib/libproc.dylib'
  extern 'int proc_pidpath(int, void*, unsigned int)'
end

def listener
  output = IO.popen(['/usr/sbin/lsof', '-nP', '-Fpu', '-iTCP:4710', '-sTCP:LISTEN'], &:read)
  rows = output.lines.grep(/^[pu]/).map(&:strip)
  return [nil, nil] if rows.empty? && $?.exitstatus == 1 && output.empty?
  return [:unknown, nil] unless rows.size == 2 && rows[0] =~ /\Ap\d+\z/ && rows[1] == "u#{Process.uid}"
  pid = rows[0][1..-1].to_i
  buf = "\0" * 4096
  return [pid, nil] unless ProcInfo.proc_pidpath(pid, buf, buf.bytesize) > 0
  [pid, buf.split("\0").first]
end

def registered?
  xml = IO.popen(['/usr/sbin/ioreg', '-a', '-r', '-d', '1', '-c', 'UADResearchOcto'], &:read)
  $?.success? && registered_xml?(xml)
end

def registered_xml?(xml)
  return false if xml.empty?
  REXML::XPath.match(REXML::Document.new(xml), '/plist/array/dict').any? do |board|
    fields = board.elements.to_a.each_slice(2).map { |k,v| [k.text, v.text] }.to_h
    [fields['idVendor'], fields['idProduct'], fields['UADUSBRegistrationStatus'],
     fields['UADUSBAudioInitStatus']] == %w[11098 2 0 0]
  end
end

def read_level
  level = IO.popen([ROOT + '/system-inventory', '--twin-monitor-level'], &:read).strip
  raise 'Invalid Twin monitor readback' unless $?.success? && level =~ /\A-?\d+\.[05]\z/ && (-96..0).cover?(level.to_f)
  level
end

def seed_gain(home, level)
  prefs = home + '/Library/Preferences/Universal Audio'
  FileUtils.mkdir_p(prefs)
  ini = prefs + '/UA Mixer Engine.ini'
  raise 'Redirected private Mixer Engine preferences' unless File.realpath(prefs) == prefs && !File.symlink?(ini)
  doc = REXML::Document.new(File.exist?(ini) ? File.binread(ini) : '<PROPERTIES/>')
  raise 'Invalid private Mixer Engine settings' unless doc.root.name == 'PROPERTIES'
  values = doc.root.get_elements("VALUE[@name='kPropCRMonitorLevel']")
  raise 'Ambiguous private monitor level' if values.size > 1
  entry = values.first || doc.root.add_element('VALUE', 'name'=>'kPropCRMonitorLevel')
  return if entry.attributes['val'] == level
  entry.attributes['val'] = level
  Tempfile.create('monitor', prefs) do |file|
    doc.write(file)
    file.flush
    File.rename(file.path, ini)
  end
end

def running?(name)
  system('/usr/bin/pgrep', '-x', '-u', Process.uid.to_s, name, out: File::NULL)
end

def supervise(home)
  sleep 1 until registered?
  child = nil
  reopen = false
  loop do
    pid, path = listener
    if path == STOCK
      if running?('Logic Pro')
        sleep 2
        next
      end
      reopen ||= running?('UAD Console')
      if child
        begin
          Process.kill('TERM', child)
        rescue Errno::ESRCH
        end
        Process.wait(child)
        child = nil
      end
      if listener == [pid, STOCK]
        begin
          Process.kill('TERM', pid)
        rescue Errno::ESRCH
        end
        sleep 0.2 while listener == [pid, STOCK]
      end
    elsif child.nil? && pid.nil?
      seed_gain(home, read_level)
      child = Process.spawn({'CFFIXED_USER_HOME'=>home}, APP, '-silent')
    elsif child && pid == child && path == APP
      system('/usr/bin/open', '-a', CONSOLE) if reopen
      Process.wait(child)
      return
    elsif child && Process.waitpid(child, Process::WNOHANG)
      raise 'Private Mixer Engine exited during handoff'
    end
    sleep 0.2
  end
end

if $PROGRAM_NAME == __FILE__
  exit 0 unless Process.uid == Integer(File.read(ROOT + '/login.uid'))
  user_home = File.realpath(Etc.getpwuid(Process.uid).dir)
  home = user_home + '/Library/Application Support/ApolloUSBResearch/MixerHome'
  unless ARGV == ['--inside']
    # Parameters keep arbitrary home paths out of sandbox profile syntax.
    paths = [user_home + '/Library/Preferences/Universal Audio', user_home + '/Music',
             '/Library/Audio/Plug-Ins', user_home + '/Library/Audio/Plug-Ins', '/Library/Frameworks']
    rules = paths.each_index.map { |i| "(subpath (param \"P#{i}\"))" }.join
    profile = "(version 1)(allow default)(deny file-write* #{rules})(deny file-read* (literal (param \"SESSION\")))"
    params = paths.each_with_index.flat_map { |p,i| ['-D', "P#{i}=#{p}"] }
    exec('/usr/bin/sandbox-exec', *params, '-D', "SESSION=#{paths.first}/LastUsedSession.uadmix",
         '-p', profile, '/usr/bin/ruby', '--disable-gems', __FILE__, '--inside')
  end
  supervise(home)
  exit 1 # KeepAlive for the selected account, including a normal engine exit.
end
