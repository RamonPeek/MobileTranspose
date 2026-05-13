package com.mobiletranspose

class AudioEngine {

    private var nativeHandle: Long = 0

    init {
        System.loadLibrary("mobiletranspose")
    }

    fun init(sampleRate: Int, channels: Int) {
        nativeHandle = nativeCreate(sampleRate, channels)
    }

    fun setSemitones(semitones: Int) {
        if (nativeHandle != 0L) nativeSetSemitones(nativeHandle, semitones)
    }

    fun process(input: ShortArray, length: Int): ShortArray {
        if (nativeHandle == 0L) return input.copyOf(length)
        return nativeProcess(nativeHandle, input, length)
    }

    fun release() {
        if (nativeHandle != 0L) {
            nativeDestroy(nativeHandle)
            nativeHandle = 0
        }
    }

    private external fun nativeCreate(sampleRate: Int, channels: Int): Long
    private external fun nativeSetSemitones(handle: Long, semitones: Int)
    private external fun nativeProcess(handle: Long, input: ShortArray, length: Int): ShortArray
    private external fun nativeDestroy(handle: Long)
}
