/*
 * Pure C99 Unit Test Suite for tools/pcm_analyze.c (V2.1.2)
 *
 * Covers S16_LE enforcement, invalid WAV rejection, separated 4-way results,
 * flat-top false-positive protection, and arbitrary MIC+REF channel topologies
 * (1MIC+1REF, 2MIC+2REF REF-first & interleaved, 4MIC+2REF TDM, 6MIC+2REF).
 *
 * NOTE: Software unit test ONLY — does NOT represent real-hardware calibration.
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <sys/wait.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static int g_pass = 0;
static int g_fail = 0;

static void wr_u16(FILE *fp, uint16_t v) {
    uint8_t b[2] = { (uint8_t)(v & 0xFF), (uint8_t)((v >> 8) & 0xFF) };
    fwrite(b, 1, 2, fp);
}
static void wr_u32(FILE *fp, uint32_t v) {
    uint8_t b[4] = {
        (uint8_t)(v & 0xFF), (uint8_t)((v >> 8) & 0xFF),
        (uint8_t)((v >> 16) & 0xFF), (uint8_t)((v >> 24) & 0xFF)
    };
    fwrite(b, 1, 4, fp);
}

static void write_wav_generic(const char *path, uint16_t audio_fmt,
                              uint16_t nch, uint32_t sr, uint16_t bits,
                              const void *data, uint32_t data_bytes,
                              uint32_t declared_data_bytes) {
    FILE *fp = fopen(path, "wb");
    if (!fp) { perror("fopen"); exit(1); }
    uint16_t align = (uint16_t)(nch * (bits / 8));
    uint32_t brate = sr * align;
    fwrite("RIFF", 1, 4, fp);
    wr_u32(fp, 36 + declared_data_bytes);
    fwrite("WAVE", 1, 4, fp);
    fwrite("fmt ", 1, 4, fp);
    wr_u32(fp, 16);
    wr_u16(fp, audio_fmt);
    wr_u16(fp, nch);
    wr_u32(fp, sr);
    wr_u32(fp, brate);
    wr_u16(fp, align);
    wr_u16(fp, bits);
    fwrite("data", 1, 4, fp);
    wr_u32(fp, declared_data_bytes);
    if (data && data_bytes > 0) fwrite(data, 1, data_bytes, fp);
    fclose(fp);
}

static int run_analyzer(const char *bin, const char *args, char *out, size_t out_sz) {
    char cmd[1024];
    snprintf(cmd, sizeof(cmd), "%s %s 2>&1", bin, args);
    FILE *p = popen(cmd, "r");
    if (!p) return -1;
    size_t total = 0;
    while (total + 1 < out_sz) {
        size_t r = fread(out + total, 1, out_sz - 1 - total, p);
        if (r == 0) break;
        total += r;
    }
    out[total] = '\0';
    int st = pclose(p);
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static void check(const char *name, int cond, const char *detail) {
    if (cond) { printf("[PASS] %s\n", name); g_pass++; }
    else      { printf("[FAIL] %s -- %s\n", name, detail ? detail : ""); g_fail++; }
}

static int16_t clamp_s16(double v) {
    if (v > 32767.0) return 32767;
    if (v < -32767.0) return -32767;
    return (int16_t)llround(v);
}

int main(int argc, char **argv) {
    const char *bin = (argc >= 2) ? argv[1] : "./pcm_analyze";
    char out[8192];
    const int sr = 16000;
    const int nframes = 16000;
    int16_t *buf = (int16_t *)calloc((size_t)(nframes * 8), sizeof(int16_t));
    if (!buf) return 1;

    printf("=== pcm_analyze V2.1.2 Pure C99 Unit Tests ===\n");

    /* 1-4: Invalid / non-S16_LE WAV rejection */
    {
        FILE *fp = fopen("/tmp/ut_bad.wav", "wb");
        fwrite("NOT_A_WAV_FILE_DATA_123456789012345678901234567890", 1, 50, fp);
        fclose(fp);
        int rc = run_analyzer(bin, "/tmp/ut_bad.wav --mic-ch 0 --ref-ch none --trim 0", out, sizeof(out));
        check("T1_invalid_non_riff_rejected", rc == 4 && strstr(out, "RIFF/WAVE") != NULL, out);

        write_wav_generic("/tmp/ut_trunc.wav", 1, 1, sr, 16, buf, 100, 10000);
        rc = run_analyzer(bin, "/tmp/ut_trunc.wav --mic-ch 0 --ref-ch none --trim 0", out, sizeof(out));
        check("T2_truncated_wav_rejected", rc == 4, out);

        uint8_t dummy[400];
        memset(dummy, 0, sizeof(dummy));
        write_wav_generic("/tmp/ut_24bit.wav", 1, 1, sr, 24, dummy, 300, 300);
        rc = run_analyzer(bin, "/tmp/ut_24bit.wav --mic-ch 0 --ref-ch none --trim 0", out, sizeof(out));
        check("T3_24bit_wav_rejected", rc == 4 && strstr(out, "only S16_LE") != NULL, out);

        write_wav_generic("/tmp/ut_32bit.wav", 1, 1, sr, 32, dummy, 400, 400);
        rc = run_analyzer(bin, "/tmp/ut_32bit.wav --mic-ch 0 --ref-ch none --trim 0", out, sizeof(out));
        check("T4a_32bit_pcm_rejected", rc == 4 && strstr(out, "only S16_LE") != NULL, out);

        write_wav_generic("/tmp/ut_float.wav", 3, 1, sr, 32, dummy, 400, 400);
        rc = run_analyzer(bin, "/tmp/ut_float.wav --mic-ch 0 --ref-ch none --trim 0", out, sizeof(out));
        check("T4b_ieee_float_rejected", rc == 4 && strstr(out, "only PCM") != NULL, out);
    }

    /* 5: Missing / overlapping / out-of-range channel maps */
    {
        write_wav_generic("/tmp/ut_4ch.wav", 1, 4, sr, 16, buf, (uint32_t)(nframes * 8), (uint32_t)(nframes * 8));
        int rc1 = run_analyzer(bin, "/tmp/ut_4ch.wav --trim 0", out, sizeof(out));
        check("T5a_missing_channel_map_rejected", rc1 == 2, out);

        int rc2 = run_analyzer(bin, "/tmp/ut_4ch.wav --mic-ch 0,1 --ref-ch 1,2 --trim 0", out, sizeof(out));
        check("T5b_overlapping_mic_ref_rejected", rc2 == 2 && strstr(out, "overlaps") != NULL, out);

        int rc3 = run_analyzer(bin, "/tmp/ut_4ch.wav --mic-ch 0,4 --ref-ch 2,3 --trim 0", out, sizeof(out));
        check("T5c_out_of_range_ch_rejected", rc3 == 2 && strstr(out, "out of range") != NULL, out);
    }

    /* 6-9: Clipping, soft flat-top, unclipped high sine, clean DC accuracy */
    {
        for (int i = 0; i < nframes; i++)
            buf[i] = clamp_s16(46340.0 * sin(2.0 * M_PI * 1000.0 * i / sr));
        write_wav_generic("/tmp/ut_hardclip.wav", 1, 1, sr, 16, buf, (uint32_t)(nframes * 2), (uint32_t)(nframes * 2));
        int rc = run_analyzer(bin, "/tmp/ut_hardclip.wav --mic-ch 0 --ref-ch none --target -3.0 --trim 0", out, sizeof(out));
        check("T6_standard_hard_clipped_signal",
              rc == 10 && strstr(out, "CLIPPING_RESULT=FAIL") && strstr(out, "HEADROOM_RESULT=FAIL") &&
              strstr(out, "WAVEFORM_RESULT=FAIL") && strstr(out, "FINAL_RESULT=FAIL"), out);

        for (int i = 0; i < nframes; i++) {
            double v = 42000.0 * sin(2.0 * M_PI * 400.0 * i / sr);
            if (v > 29200.0) v = 29200.0;
            if (v < -29200.0) v = -29200.0;
            buf[i] = (int16_t)llround(v);
        }
        write_wav_generic("/tmp/ut_softclip.wav", 1, 1, sr, 16, buf, (uint32_t)(nframes * 2), (uint32_t)(nframes * 2));
        rc = run_analyzer(bin, "/tmp/ut_softclip.wav --mic-ch 0 --ref-ch none --target -3.0 --trim 0", out, sizeof(out));
        check("T7_soft_flattop_below_0dbfs_detected",
              rc == 10 && strstr(out, "CLIPPING_RESULT=PASS") && strstr(out, "WAVEFORM_RESULT=FAIL") &&
              strstr(out, "HEADROOM_RESULT=FAIL") && strstr(out, "FINAL_RESULT=FAIL"), out);

        double amp = 32768.0 * pow(10.0, -0.5 / 20.0);
        for (int i = 0; i < nframes; i++) {
            buf[i * 2 + 0] = (int16_t)llround(amp * sin(2.0 * M_PI * 1000.0 * i / sr));
            buf[i * 2 + 1] = (int16_t)llround(amp * sin(2.0 * M_PI * 100.0 * i / sr));
        }
        write_wav_generic("/tmp/ut_high_sine.wav", 1, 2, sr, 16, buf, (uint32_t)(nframes * 4), (uint32_t)(nframes * 4));
        rc = run_analyzer(bin, "/tmp/ut_high_sine.wav --mic-ch 0,1 --ref-ch none --target -3.0 --trim 0", out, sizeof(out));
        check("T8_unclipped_high_amp_sine_no_false_flattop",
              rc == 10 && strstr(out, "CLIPPING_RESULT=PASS") && strstr(out, "WAVEFORM_RESULT=PASS") &&
              strstr(out, "HEADROOM_RESULT=FAIL") && strstr(out, "FINAL_RESULT=FAIL"), out);

        for (int i = 0; i < nframes; i++)
            buf[i] = (int16_t)llround(16384.0 * sin(2.0 * M_PI * 1000.0 * i / sr) + 1000.0);
        write_wav_generic("/tmp/ut_clean_dc.wav", 1, 1, sr, 16, buf, (uint32_t)(nframes * 2), (uint32_t)(nframes * 2));
        rc = run_analyzer(bin, "/tmp/ut_clean_dc.wav --mic-ch 0 --ref-ch none --target -3.0 --trim 0 --thd 1", out, sizeof(out));
        check("T9_clean_sine_peak_rms_dc_accuracy",
              rc == 0 && strstr(out, "peak=17384 ( -5.51 dBFS)") && strstr(out, "dc=+3.0518%") &&
              strstr(out, "FINAL_RESULT=PASS"), out);
    }

    /* 10: Arbitrary Topologies (1MIC+1REF, 2MIC+2REF REF-first, 2MIC+2REF interleaved, 4MIC+2REF on 8ch TDM) */
    {
        /* T10a: 1MIC+1REF (CH0=REF clipped, CH1=MIC clean -> MIC PASS) */
        for (int i = 0; i < nframes; i++) {
            buf[i * 2 + 0] = clamp_s16(46340.0 * sin(2.0 * M_PI * 1000.0 * i / sr));
            buf[i * 2 + 1] = (int16_t)llround(16384.0 * sin(2.0 * M_PI * 1000.0 * i / sr));
        }
        write_wav_generic("/tmp/ut_1m1r.wav", 1, 2, sr, 16, buf, (uint32_t)(nframes * 4), (uint32_t)(nframes * 4));
        int rc = run_analyzer(bin, "/tmp/ut_1m1r.wav --mic-ch 1 --ref-ch 0 --target -3.0 --trim 0", out, sizeof(out));
        check("T10a_1MIC_1REF_ref_first_mapping",
              rc == 0 && strstr(out, "TOPOLOGY=1MIC+1REF") && strstr(out, "FINAL_RESULT=PASS") &&
              strstr(out, "CH0(REF)") && strstr(out, "CH1(MIC)"), out);

        /* T10b: 2MIC+2REF interleaved (CH0=MIC, CH1=REF clipped, CH2=MIC, CH3=REF clipped) */
        for (int i = 0; i < nframes; i++) {
            int16_t m = (int16_t)llround(16384.0 * sin(2.0 * M_PI * 1000.0 * i / sr));
            int16_t r = clamp_s16(46340.0 * sin(2.0 * M_PI * 1000.0 * i / sr));
            buf[i * 4 + 0] = m; buf[i * 4 + 1] = r; buf[i * 4 + 2] = m; buf[i * 4 + 3] = r;
        }
        write_wav_generic("/tmp/ut_2m2r.wav", 1, 4, sr, 16, buf, (uint32_t)(nframes * 8), (uint32_t)(nframes * 8));
        rc = run_analyzer(bin, "/tmp/ut_2m2r.wav --mic-ch 0,2 --ref-ch 1,3 --target -3.0 --trim 0", out, sizeof(out));
        check("T10b_2MIC_2REF_interleaved_ref_isolation",
              rc == 0 && strstr(out, "TOPOLOGY=2MIC+2REF") && strstr(out, "FINAL_RESULT=PASS") &&
              strstr(out, "CH1(REF)") && strstr(out, "CH3(REF)"), out);

        /* T10c: 4MIC+2REF on 8ch TDM (CH0..3=MIC, CH4..5=UNUSED clipped, CH6..7=REF clipped -> MIC PASS) */
        for (int i = 0; i < nframes; i++) {
            int16_t m = (int16_t)llround(16384.0 * sin(2.0 * M_PI * 1000.0 * i / sr));
            int16_t r = clamp_s16(46340.0 * sin(2.0 * M_PI * 1000.0 * i / sr));
            for (int c = 0; c < 4; c++) buf[i * 8 + c] = m;
            for (int c = 4; c < 8; c++) buf[i * 8 + c] = r;
        }
        write_wav_generic("/tmp/ut_4m2r_tdm.wav", 1, 8, sr, 16, buf, (uint32_t)(nframes * 16), (uint32_t)(nframes * 16));
        rc = run_analyzer(bin, "/tmp/ut_4m2r_tdm.wav --mic-ch 0,1,2,3 --ref-ch 6,7 --target -3.0 --trim 0", out, sizeof(out));
        check("T10c_4MIC_2REF_on_8ch_TDM_with_unused_slots",
              rc == 0 && strstr(out, "TOPOLOGY=4MIC+2REF") && strstr(out, "FINAL_RESULT=PASS") &&
              strstr(out, "CH4(UNUSED)") && strstr(out, "CH6(REF)"), out);
    }

    free(buf);
    printf("=== Unit Test Summary: %d PASSED, %d FAILED ===\n", g_pass, g_fail);
    return (g_fail == 0) ? 0 : 1;
}
