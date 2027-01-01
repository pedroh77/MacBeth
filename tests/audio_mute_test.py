"""Offline validation of FNV_MUTE_AUDIO across native audio/video/DirectShow paths."""
from pathlib import Path
import re
import subprocess
import tempfile

from native_test_toolchain import COMPILER, PLATFORM_FLAGS, ROOT

DRIVER = r'''
#import <AVFoundation/AVFoundation.h>
#import <Foundation/Foundation.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#import "FNVNativeMedia.h"

int fnv_audio_env_muted(void);
void fnv_audio_render_buffers(float *left, float *right, unsigned frames, double rate, int muted);

void fnv_audio_mix(float *left, float *right, unsigned frames, double rate) {
    (void)rate;
    for (unsigned i = 0; i < frames; i++) {
        if (left) left[i] = 0.5f;
        if (right) right[i] = -0.5f;
    }
}
void fnv_video_all_active(int active) { (void)active; }
void fnv_dshow_all_active(int active) { (void)active; }

static int check_env(void) {
    unsetenv("FNV_MUTE_AUDIO");
    if (fnv_audio_env_muted() != 0) { fprintf(stderr, "env unset failed\n"); return 1; }
    setenv("FNV_MUTE_AUDIO", "0", 1);
    if (fnv_audio_env_muted() != 0) { fprintf(stderr, "env 0 failed\n"); return 1; }
    setenv("FNV_MUTE_AUDIO", "2", 1);
    if (fnv_audio_env_muted() != 0) { fprintf(stderr, "env 2 failed\n"); return 1; }
    setenv("FNV_MUTE_AUDIO", "1", 1);
    if (fnv_audio_env_muted() != 1) { fprintf(stderr, "env 1 failed\n"); return 1; }
    unsetenv("FNV_MUTE_AUDIO");
    return 0;
}

static int check_render_buffers(void) {
    float left[32], right[32];
    for (unsigned i = 0; i < 32; i++) { left[i] = 7.0f; right[i] = -7.0f; }
    fnv_audio_render_buffers(left, right, 32, 48000.0, 0);
    for (unsigned i = 0; i < 32; i++) {
        if (left[i] != 0.5f || right[i] != -0.5f) {
            fprintf(stderr, "unmuted render mismatch at %u: %f %f\n", i, left[i], right[i]);
            return 1;
        }
    }
    for (unsigned i = 0; i < 32; i++) { left[i] = 1.0f; right[i] = -1.0f; }
    fnv_audio_render_buffers(left, right, 32, 48000.0, 1);
    for (unsigned i = 0; i < 32; i++) {
        if (left[i] != 0.0f || right[i] != 0.0f) {
            fprintf(stderr, "muted render mismatch at %u: %f %f\n", i, left[i], right[i]);
            return 1;
        }
    }
    return 0;
}

static int check_offline_engine(void) {
    const AVAudioFrameCount frames = 512;
    NSError *error = nil;
    AVAudioFormat *format = [[AVAudioFormat alloc] initStandardFormatWithSampleRate:48000.0 channels:2];
    if (!format) { fprintf(stderr, "format creation failed\n"); return 1; }
    AVAudioEngine *engine = [[AVAudioEngine alloc] init];
    __block int renderMuted = 0;
    AVAudioSourceNode *source = [[AVAudioSourceNode alloc] initWithFormat:format
        renderBlock:^OSStatus(BOOL *silence, const AudioTimeStamp *time, AVAudioFrameCount frameCount, AudioBufferList *data) {
            (void)time;
            int muted = renderMuted;
            if (data->mNumberBuffers == 2) {
                fnv_audio_render_buffers((float *)data->mBuffers[0].mData,
                                         (float *)data->mBuffers[1].mData,
                                         (unsigned)frameCount, 48000.0, muted);
            } else {
                for (unsigned i = 0; i < data->mNumberBuffers; i++)
                    memset(data->mBuffers[i].mData, 0, data->mBuffers[i].mDataByteSize);
            }
            if (muted) {
                for (unsigned i = 0; i < data->mNumberBuffers; i++)
                    memset(data->mBuffers[i].mData, 0, data->mBuffers[i].mDataByteSize);
                *silence = YES;
            } else {
                *silence = NO;
            }
            return noErr;
        }];
    [engine attachNode:source];
    [engine connect:source to:engine.mainMixerNode format:format];
    if (![engine enableManualRenderingMode:AVAudioEngineManualRenderingModeOffline
                                    format:format
                         maximumFrameCount:frames
                                      error:&error]) {
        fprintf(stderr, "enableManualRenderingMode failed: %s\n", error.localizedDescription.UTF8String);
        return 1;
    }
    if (![engine startAndReturnError:&error]) {
        fprintf(stderr, "manual engine start failed: %s\n", error.localizedDescription.UTF8String);
        return 1;
    }

    AVAudioPCMBuffer *buffer = [[AVAudioPCMBuffer alloc] initWithPCMFormat:format frameCapacity:frames];
    AVAudioEngineManualRenderingStatus status = [engine renderOffline:frames toBuffer:buffer error:&error];
    if (status != AVAudioEngineManualRenderingStatusSuccess || buffer.frameLength != frames) {
        fprintf(stderr, "unmuted offline render failed status=%ld frames=%u: %s\n",
                (long)status, (unsigned)buffer.frameLength,
                error ? error.localizedDescription.UTF8String : "no error");
        return 1;
    }
    const float *left = buffer.floatChannelData[0];
    const float *right = buffer.floatChannelData[1];
    for (unsigned i = 0; i < frames; i++) {
        if (!(left[i] > 0.4f && left[i] < 0.6f) ||
            !(right[i] < -0.4f && right[i] > -0.6f)) {
            fprintf(stderr, "unmuted offline sample %u mismatch: %f %f\n", i, left[i], right[i]);
            return 1;
        }
    }

    renderMuted = 1;
    engine.mainMixerNode.outputVolume = 0.0f;
    AVAudioPCMBuffer *mutedBuffer = [[AVAudioPCMBuffer alloc] initWithPCMFormat:format frameCapacity:frames];
    status = [engine renderOffline:frames toBuffer:mutedBuffer error:&error];
    if (status != AVAudioEngineManualRenderingStatusSuccess || mutedBuffer.frameLength != frames) {
        fprintf(stderr, "muted offline render failed status=%ld frames=%u: %s\n",
                (long)status, (unsigned)mutedBuffer.frameLength,
                error ? error.localizedDescription.UTF8String : "no error");
        return 1;
    }
    left = mutedBuffer.floatChannelData[0];
    right = mutedBuffer.floatChannelData[1];
    for (unsigned i = 0; i < frames; i++) {
        if (left[i] != 0.0f || right[i] != 0.0f) {
            fprintf(stderr, "muted offline sample %u not zero: %f %f\n", i, left[i], right[i]);
            return 1;
        }
    }
    [engine stop];
    return 0;
}

int main(void) {
    @autoreleasepool {
        if (check_env() || check_render_buffers() || check_offline_engine()) return 1;
        printf("audio mute checks passed\n");
        return 0;
    }
}
'''


def segment(source: str, start: str, end: str) -> str:
    begin = source.index(start)
    finish = source.index(end, begin + len(start)) if end else len(source)
    return source[begin:finish]


def check_sources() -> None:
    video = (ROOT / "macos/FNVNativeVideo.m").read_text()
    assert "static int fnv_video_env_muted(void)" in video
    for start, end in (
        ("uintptr_t fnv_video_open(", "double fnv_video_time("),
        ("void fnv_video_pause(", "void fnv_video_close("),
        ("void fnv_video_all_active(", None),
    ):
        body = segment(video, start, end)
        assert "fnv_video_env_muted()" in body, start
        assert re.search(r"\.muted\s*=\s*YES\s*;", body), start
        assert re.search(r"\.volume\s*=\s*0\.0f\s*;", body), start

    dshow = (ROOT / "upstream/recomp/host/dshow.m").read_text()
    for start, end in (
        ("static int prepare_player(", "static void GB_Render("),
        ("static void BA_put_Volume(", "static void BA_get_Volume("),
        ("static void MC_Run(", "static void MC_Pause("),
    ):
        body = segment(dshow, start, end)
        assert "fnv_dshow_muted()" in body, start


def main() -> None:
    check_sources()
    with tempfile.TemporaryDirectory(prefix="fnv-audio-mute-") as temp:
        temp_path = Path(temp)
        driver = temp_path / "audio_mute_test.m"
        binary = temp_path / "audio_mute_test"
        driver.write_text(DRIVER)
        subprocess.run(
            [
                *COMPILER,
                *PLATFORM_FLAGS,
                "-fobjc-arc",
                "-O1",
                "-I",
                str(ROOT / "macos"),
                str(driver),
                str(ROOT / "macos/FNVNativeMedia.m"),
                "-framework",
                "AVFoundation",
                "-framework",
                "Foundation",
                "-framework",
                "AudioToolbox",
                "-o",
                str(binary),
            ],
            check=True,
        )
        res = subprocess.run([str(binary)], capture_output=True, text=True, timeout=30)
        print(res.stdout + res.stderr, end="", flush=True)
        assert res.returncode == 0, f"audio_mute_test failed (exit {res.returncode})"
        assert "audio mute checks passed" in res.stdout
    print("PASS", flush=True)


if __name__ == "__main__":
    main()
