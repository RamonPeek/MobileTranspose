#include <jni.h>
#include <cmath>
#include <cstring>
#include <vector>
#include <android/log.h>
#include "kiss_fft.h"

#define LOG_TAG "MobileTranspose"
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

static constexpr int FFT_SIZE  = 2048;
static constexpr int HOP_SIZE  = 512;
static constexpr int OVERLAP   = FFT_SIZE / HOP_SIZE;  // 4

struct Channel {
    std::vector<float> inputBuffer;
    std::vector<float> outputBuffer;
    std::vector<float> lastPhase;
    std::vector<float> sumPhase;
    std::vector<float> window;
    int inputFill = 0;

    void init() {
        inputBuffer.assign(FFT_SIZE, 0.f);
        outputBuffer.assign(FFT_SIZE * 2, 0.f);
        lastPhase.assign(FFT_SIZE / 2 + 1, 0.f);
        sumPhase.assign(FFT_SIZE / 2 + 1, 0.f);
        // Hann window
        window.resize(FFT_SIZE);
        for (int i = 0; i < FFT_SIZE; ++i)
            window[i] = 0.5f * (1.f - cosf(2.f * (float)M_PI * i / (FFT_SIZE - 1)));
        inputFill = 0;
    }
};

struct AudioEngine {
    int sampleRate;
    int channels;
    float pitchRatio = 1.f;
    float semitones   = 0.f;

    std::vector<Channel> ch;

    kiss_fft_cfg fwdCfg  = nullptr;
    kiss_fft_cfg invCfg  = nullptr;

    std::vector<kiss_fft_cpx> fftIn;
    std::vector<kiss_fft_cpx> fftOut;
    std::vector<kiss_fft_cpx> ifftIn;
    std::vector<kiss_fft_cpx> ifftOut;

    // Output ring buffer per channel (interleaved after mixing)
    std::vector<float> outRing;
    int outWrite = 0;
    int outRead  = 0;

    void init(int sr, int c) {
        sampleRate = sr;
        channels   = c;
        ch.resize(c);
        for (auto& chan : ch) chan.init();

        fwdCfg  = kiss_fft_alloc(FFT_SIZE, 0, nullptr, nullptr);
        invCfg  = kiss_fft_alloc(FFT_SIZE, 1, nullptr, nullptr);
        fftIn.resize(FFT_SIZE);
        fftOut.resize(FFT_SIZE);
        ifftIn.resize(FFT_SIZE);
        ifftOut.resize(FFT_SIZE);

        outRing.assign(FFT_SIZE * 8 * c, 0.f);
        outWrite = 0;
        outRead  = 0;
    }

    void setSemitones(int s) {
        semitones  = (float)s;
        pitchRatio = powf(2.f, semitones / 12.f);
    }

    void release() {
        if (fwdCfg) { kiss_fft_free(fwdCfg); fwdCfg = nullptr; }
        if (invCfg) { kiss_fft_free(invCfg); invCfg = nullptr; }
    }

    // Process one channel frame of FFT_SIZE samples, return FFT_SIZE output samples
    void processFrame(Channel& chan, float* out) {
        const float freqPerBin = (float)sampleRate / FFT_SIZE;
        const float expectedPhaseInc = 2.f * (float)M_PI * HOP_SIZE / FFT_SIZE;
        const float norm = 1.f / (FFT_SIZE * OVERLAP);

        // Build FFT input from windowed input buffer
        for (int i = 0; i < FFT_SIZE; ++i) {
            fftIn[i].r = chan.inputBuffer[i] * chan.window[i];
            fftIn[i].i = 0.f;
        }
        kiss_fft(fwdCfg, fftIn.data(), fftOut.data());

        // Phase vocoder analysis + synthesis
        for (int k = 0; k <= FFT_SIZE / 2; ++k) {
            float re = fftOut[k].r, im = fftOut[k].i;
            float mag   = sqrtf(re * re + im * im);
            float phase = atan2f(im, re);

            float delta  = phase - chan.lastPhase[k];
            chan.lastPhase[k] = phase;

            // Subtract expected phase increment
            delta -= (float)k * expectedPhaseInc;

            // Wrap to [-pi, pi]
            delta -= 2.f * (float)M_PI * floorf((delta + (float)M_PI) / (2.f * (float)M_PI));

            // True frequency
            float trueFreq = (float)k * freqPerBin + delta * (float)sampleRate / (2.f * (float)M_PI * HOP_SIZE);

            // Pitch shift: scale the bin index
            int newBin = (int)(k * pitchRatio + 0.5f);
            if (newBin < 0 || newBin > FFT_SIZE / 2) {
                continue;
            }

            chan.sumPhase[newBin] += 2.f * (float)M_PI * trueFreq * pitchRatio * HOP_SIZE / (float)sampleRate;

            ifftIn[newBin].r = mag * cosf(chan.sumPhase[newBin]);
            ifftIn[newBin].i = mag * sinf(chan.sumPhase[newBin]);
            // Mirror
            if (newBin > 0 && newBin < FFT_SIZE / 2) {
                ifftIn[FFT_SIZE - newBin].r =  ifftIn[newBin].r;
                ifftIn[FFT_SIZE - newBin].i = -ifftIn[newBin].i;
            }
        }

        kiss_fft(invCfg, ifftIn.data(), ifftOut.data());

        // Overlap-add into output buffer
        for (int i = 0; i < FFT_SIZE; ++i) {
            chan.outputBuffer[i] += ifftOut[i].r * chan.window[i] * norm;
        }

        // Copy one hop of output
        for (int i = 0; i < HOP_SIZE; ++i)
            out[i] = chan.outputBuffer[i];

        // Shift output buffer left by one hop
        memmove(chan.outputBuffer.data(),
                chan.outputBuffer.data() + HOP_SIZE,
                (FFT_SIZE - HOP_SIZE) * sizeof(float));
        memset(chan.outputBuffer.data() + FFT_SIZE - HOP_SIZE, 0, HOP_SIZE * sizeof(float));

        // Clear ifftIn for next frame
        memset(ifftIn.data(), 0, FFT_SIZE * sizeof(kiss_fft_cpx));
    }

    // Process interleaved short[] input, return interleaved short[] output
    std::vector<int16_t> process(const int16_t* input, int length) {
        std::vector<int16_t> result(length, 0);

        // De-interleave, push into channel buffers, run vocoder when we have HOP_SIZE samples
        int frames = length / channels;

        // Per-channel deinterleaved output accumulator
        std::vector<std::vector<float>> chanOut(channels);
        for (int c = 0; c < channels; ++c)
            chanOut[c].reserve(frames);

        for (int i = 0; i < frames; ++i) {
            for (int c = 0; c < channels; ++c) {
                Channel& chan = ch[c];
                // Write new sample into the last HOP_SIZE slots of inputBuffer
                chan.inputBuffer[FFT_SIZE - HOP_SIZE + chan.inputFill] =
                    input[i * channels + c] / 32768.f;
                chan.inputFill++;

                if (chan.inputFill >= HOP_SIZE) {
                    float hopOut[HOP_SIZE];
                    processFrame(chan, hopOut);
                    for (int j = 0; j < HOP_SIZE; ++j)
                        chanOut[c].push_back(hopOut[j]);

                    // Slide window forward by one hop
                    memmove(chan.inputBuffer.data(),
                            chan.inputBuffer.data() + HOP_SIZE,
                            (FFT_SIZE - HOP_SIZE) * sizeof(float));
                    chan.inputFill = 0;
                }
            }
        }

        // Re-interleave
        int outFrames = (int)chanOut[0].size();
        int outSamples = outFrames * channels;
        if (outSamples > length) outSamples = length;
        for (int i = 0; i < outFrames && i * channels < (int)result.size(); ++i) {
            for (int c = 0; c < channels; ++c) {
                float s = chanOut[c][i];
                if (s >  1.f) s =  1.f;
                if (s < -1.f) s = -1.f;
                result[i * channels + c] = (int16_t)(s * 32767.f);
            }
        }

        return result;
    }
};

// ---- JNI ----

extern "C" {

JNIEXPORT jlong JNICALL
Java_com_mobiletranspose_AudioEngine_nativeCreate(JNIEnv*, jobject, jint sampleRate, jint channels) {
    auto* eng = new AudioEngine();
    eng->init(sampleRate, channels);
    return (jlong)(intptr_t)eng;
}

JNIEXPORT void JNICALL
Java_com_mobiletranspose_AudioEngine_nativeSetSemitones(JNIEnv*, jobject, jlong handle, jint semitones) {
    reinterpret_cast<AudioEngine*>(handle)->setSemitones(semitones);
}

JNIEXPORT jshortArray JNICALL
Java_com_mobiletranspose_AudioEngine_nativeProcess(JNIEnv* env, jobject,
                                                    jlong handle,
                                                    jshortArray inputArray,
                                                    jint length) {
    auto* eng = reinterpret_cast<AudioEngine*>(handle);
    jshort* inputPtr = env->GetShortArrayElements(inputArray, nullptr);

    std::vector<int16_t> output = eng->process(inputPtr, length);

    env->ReleaseShortArrayElements(inputArray, inputPtr, JNI_ABORT);

    jshortArray result = env->NewShortArray((jsize)output.size());
    env->SetShortArrayRegion(result, 0, (jsize)output.size(),
                             reinterpret_cast<const jshort*>(output.data()));
    return result;
}

JNIEXPORT void JNICALL
Java_com_mobiletranspose_AudioEngine_nativeDestroy(JNIEnv*, jobject, jlong handle) {
    auto* eng = reinterpret_cast<AudioEngine*>(handle);
    eng->release();
    delete eng;
}

} // extern "C"
