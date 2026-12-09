// Shared with the host test that supplies USB submission and completion results.
bool TwinDuplex::readyToRetire(unsigned index) const
{
    return stream[capture].slots[index].done && (stream[playback].slots[index].done || index==captureOnlySlot);
}

bool TwinDuplex::awaitOutstandingPairs(unsigned refusedSlot,uint64_t waitMs,bool captureAccepted)
{
    uint64_t deadline=0;
    clock_interval_to_deadline(static_cast<unsigned>(waitMs),kMillisecondScale,&deadline);
    IOLockLock(state);
    bool ready=running && !stream[playback].slots[refusedSlot].pending &&
                        (captureAccepted || !stream[capture].slots[refusedSlot].pending);
    // Drain the older slots first, then the lone accepted IN, under one deadline.
    unsigned count=captureAccepted ? depth : depth-1;
    for (unsigned offset=1;ready && offset<=count;++offset) {
        unsigned index=(refusedSlot+offset)%depth;
        for (unsigned d=(index==refusedSlot ? capture : playback); d<=capture; ++d) {
            auto& slot=stream[d].slots[index];
            while (running && slot.pending) {
                lateWaitSlot=&slot;
                auto wake=IOLockSleepDeadline(state,&slot,deadline,THREAD_UNINT);
                lateWaitSlot=nullptr;
                if (wake==THREAD_TIMED_OUT && slot.pending) break;
            }
            if (!running || slot.pending || !slot.done) { ready=false; break; }
        }
    }
    IOLockUnlock(state);
    if (!ready) return false;
    // stopLocked waits for this retirement before freeing buffers. Check the
    // returned payloads without advancing cursors or delivering callbacks.
    for (unsigned offset=1;offset<depth;++offset)
        if (!validPair((refusedSlot+offset)%depth)) return false;
    return !captureAccepted || validPair(refusedSlot,true);
}

bool TwinDuplex::resumeLatePair(unsigned index,uint64_t requested,uint64_t outputFrame,bool captureAccepted)
{
    const uint64_t before=control->getDevice()->getFrameNumber();
    uint64_t after=0;
    bool drained=false;
    uint64_t first=twin_resume_frame(requested,outputFrame,before,nominalHz,ring);
    if (first && !silentRefills) {
        const uint64_t remaining=twin_max_resume_gap(nominalHz,ring)-(first-requested);
        drained=awaitOutstandingPairs(index,remaining,captureAccepted);
        if (drained) after=control->getDevice()->getFrameNumber();
        first=drained ? twin_resume_frame(requested,outputFrame,after,nominalHz,ring) : 0;
    }
    recordLateDecision(requested,before,after,silentRefills ? 0 : first,drained);
    if (!first || silentRefills) {
        IOLog("UAD USB Twin: late pair stopped, slot %u target %llu OUT %llu current %llu priming %u accepted IN %u\n",
              index,requested,outputFrame,drained ? after : before,silentRefills,static_cast<unsigned>(captureAccepted));
        return false;
    }
    nextFrame[capture]=nextFrame[playback]=first;
    IOLog("UAD USB Twin: rebased late duplex pair from %llu to %llu at USB frame %llu (accepted IN %u)\n",
          requested,first,after,static_cast<unsigned>(captureAccepted));
    return true;
}

bool TwinDuplex::submitPair(unsigned index)
{
    // retire() has consumed this slot's capture before asking for a refill.
    if (index==captureOnlySlot) captureOnlySlot=depth;
    const uint64_t requested=nextFrame[capture];
    IOReturn failure=kIOReturnSuccess;
    if (!submit(capture,index,&failure)) {
        if (failure!=kIOReturnIsoTooOld || !resumeLatePair(index,requested,nextFrame[playback],false)) {
            __atomic_store_n(&ioError,static_cast<unsigned>(failure),__ATOMIC_RELEASE);
            return false;
        }
        if (!submit(capture,index)) return false;
        silentRefills=depth;
    }
    if (silentRefills) {
        auto *buffer=stream[playback].slots[index].buffer;
        __builtin_memset(buffer->getBytesNoCopy(),0,buffer->getLength());
    }
    const uint64_t outputFrame=nextFrame[playback];
    if (!submit(playback,index,&failure)) {
        if (failure!=kIOReturnIsoTooOld || silentRefills || !resumeLatePair(index,requested,outputFrame,true)) {
            __atomic_store_n(&ioError,static_cast<unsigned>(failure),__ATOMIC_RELEASE);
            return false;
        }
        // The original IN is complete and still holds audio for its place in
        // the ring. Leave OUT uncompleted. The next retirement starts both
        // pipes at the new frame, followed by one queue of silent playback.
        captureOnlySlot=index;
        silentRefills=depth;
        return true;
    }
    if (silentRefills) --silentRefills;
    return true;
}
