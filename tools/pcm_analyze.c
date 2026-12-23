/*
 * Lightweight Pure C99 Multi-Channel PCM / Clipping / Waveform / THD Analyzer (V2.1.2)
 *
 * - Strictly supports S16_LE (16-bit signed little-endian PCM) WAV files only.
 * - Supports arbitrary MIC + REF channel counts & arbitrary PCM channel indices
 *   (e.g., 1MIC+1REF, 2MIC+2REF, 4MIC+2REF, 6MIC+2REF, REF-first, interleaved, TDM unused).
 * - Requires explicit --mic-ch <i0,i1,...> and --ref-ch <j0,j1,...|none>.
 *   Never assumes CH0/CH1 are MIC or last channels are REF.
 * - Outputs separated judgments:
 *   CLIPPING_RESULT, HEADROOM_RESULT, WAVEFORM_RESULT, FINAL_RESULT
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <ctype.h>
#include <math.h>
#include <sys/stat.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define MAX_CH           32
#define MIN_SAMPLE_RATE  8000
#define MAX_SAMPLE_RATE  192000
#define S16_FULL_SCALE   32768.0
#define S16_CLIP_THR     32767

typedef enum {
    ROLE_UNUSED = 0,
    ROLE_MIC    = 1,
    ROLE_REF    = 2
} ch_role_t;

typedef struct {
    int       ch;
    ch_role_t role;
    uint64_t  frames;
    int32_t   peak_raw;
    double    peak_dbfs;
    double    rms_raw;
    double    rms_dbfs;
    double    dc_offset_raw;
    double    dc_pct;
    double    crest_db;
    uint64_t  clip_cnt;
    double    clip_ratio;
    uint32_t  max_consec_fs;
    uint32_t  flat_top_runs;
    uint64_t  near_fs_cnt;
    double    f1k_db;
    double    thd_db;
    int       clip_pass;
    int       headroom_pass;
    int       waveform_pass;
    int       final_pass;
} ch_stat_t;

typedef struct {
    int      num_channels;
    int      sample_rate;
    uint16_t audio_format;
    uint16_t bits_per_sample;
    uint16_t block_align;
    uint32_t byte_rate;
    uint32_t data_offset;
    uint32_t data_bytes;
    uint64_t file_size;
} wav_info_t;

static uint16_t rd_u16(const uint8_t *p) {
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static const char *role_str(ch_role_t r) {
    if (r == ROLE_MIC) return "MIC";
    if (r == ROLE_REF) return "REF";
    return "UNUSED";
}

static int parse_ch_list(const char *spec, int allow_none, int *out_list, int max_out, int *out_cnt) {
    *out_cnt = 0;
    if (!spec || spec[0] == '\0') return -1;
    if (allow_none && strcmp(spec, "none") == 0) return 0;

    const char *p = spec;
    while (*p) {
        if (!isdigit((unsigned char)*p)) return -1;
        char *end = NULL;
        long v = strtol(p, &end, 10);
        if (end == p || v < 0 || v >= MAX_CH) return -1;
        if (*out_cnt >= max_out) return -1;
        out_list[(*out_cnt)++] = (int)v;
        if (*end == '\0') break;
        if (*end != ',') return -1;
        p = end + 1;
        if (*p == '\0') return -1; /* trailing comma */
    }
    return (*out_cnt > 0) ? 0 : -1;
}

static double goertzel_mag_db(const double *x, size_t n, int fs, double freq) {
    if (n < 64 || freq <= 0.0 || freq >= fs * 0.5) return -120.0;
    double k = floor(0.5 + (n * freq) / fs);
    double w = (2.0 * M_PI * k) / n;
    double coeff = 2.0 * cos(w);
    double s0 = 0.0, s1 = 0.0, s2 = 0.0;
    for (size_t i = 0; i < n; i++) {
        double win = 0.5 * (1.0 - cos((2.0 * M_PI * i) / (n - 1)));
        s0 = x[i] * win + coeff * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    double power = s1 * s1 + s2 * s2 - coeff * s1 * s2;
    if (power <= 1e-24) return -120.0;
    double mag = (4.0 * sqrt(power)) / (double)n;
    return 20.0 * log10(mag + 1e-12);
}

static int parse_wav_s16le(FILE *fp, wav_info_t *info, char *err_buf, size_t err_sz) {
    memset(info, 0, sizeof(*info));

    if (fseek(fp, 0, SEEK_END) != 0) {
        snprintf(err_buf, err_sz, "cannot seek input file");
        return -1;
    }
    long fsz = ftell(fp);
    if (fsz < 44) {
        snprintf(err_buf, err_sz, "file too small (%ld bytes) to be a valid WAV", fsz);
        return -1;
    }
    info->file_size = (uint64_t)fsz;
    rewind(fp);

    uint8_t riff_hdr[12];
    if (fread(riff_hdr, 1, 12, fp) != 12) {
        snprintf(err_buf, err_sz, "failed to read RIFF header");
        return -1;
    }
    if (memcmp(riff_hdr, "RIFF", 4) != 0 || memcmp(riff_hdr + 8, "WAVE", 4) != 0) {
        snprintf(err_buf, err_sz, "missing RIFF/WAVE signature");
        return -1;
    }
    uint32_t riff_size = rd_u32(riff_hdr + 4);
    if ((uint64_t)riff_size + 8 > info->file_size) {
        snprintf(err_buf, err_sz, "RIFF declared size (%u + 8) exceeds file size (%llu)",
                 riff_size, (unsigned long long)info->file_size);
        return -1;
    }

    int found_fmt = 0, found_data = 0;
    uint64_t pos = 12;

    while (pos + 8 <= info->file_size && !(found_fmt && found_data)) {
        uint8_t chdr[8];
        if (fseek(fp, (long)pos, SEEK_SET) != 0 || fread(chdr, 1, 8, fp) != 8) {
            snprintf(err_buf, err_sz, "unexpected EOF reading chunk header at offset %llu",
                     (unsigned long long)pos);
            return -1;
        }
        uint32_t csize = rd_u32(chdr + 4);
        uint64_t cdata_pos = pos + 8;

        if (cdata_pos + csize > info->file_size) {
            snprintf(err_buf, err_sz, "chunk '%.4s' size (%u) exceeds file length (%llu)",
                     (const char *)chdr, csize, (unsigned long long)info->file_size);
            return -1;
        }

        if (memcmp(chdr, "fmt ", 4) == 0) {
            if (csize < 16) {
                snprintf(err_buf, err_sz, "fmt chunk too small (%u bytes)", csize);
                return -1;
            }
            uint8_t fmt[16];
            if (fread(fmt, 1, 16, fp) != 16) {
                snprintf(err_buf, err_sz, "failed to read fmt chunk");
                return -1;
            }
            info->audio_format    = rd_u16(fmt + 0);
            info->num_channels    = (int)rd_u16(fmt + 2);
            info->sample_rate     = (int)rd_u32(fmt + 4);
            info->byte_rate       = rd_u32(fmt + 8);
            info->block_align     = rd_u16(fmt + 12);
            info->bits_per_sample = rd_u16(fmt + 14);
            found_fmt = 1;
        } else if (memcmp(chdr, "data", 4) == 0) {
            info->data_offset = (uint32_t)cdata_pos;
            info->data_bytes  = csize;
            found_data = 1;
        }

        pos = cdata_pos + csize + (csize & 1U);
    }

    if (!found_fmt) { snprintf(err_buf, err_sz, "missing 'fmt ' chunk"); return -1; }
    if (!found_data) { snprintf(err_buf, err_sz, "missing 'data' chunk"); return -1; }

    if (info->audio_format != 1) {
        snprintf(err_buf, err_sz, "unsupported WAV audio format (%u); only PCM (1) S16_LE is supported",
                 info->audio_format);
        return -1;
    }
    if (info->bits_per_sample != 16) {
        snprintf(err_buf, err_sz, "unsupported bit depth (%u-bit); only S16_LE (16-bit) is supported",
                 info->bits_per_sample);
        return -1;
    }
    if (info->num_channels < 1 || info->num_channels > MAX_CH) {
        snprintf(err_buf, err_sz, "invalid channel count (%d); expected 1..%d",
                 info->num_channels, MAX_CH);
        return -1;
    }
    if (info->sample_rate < MIN_SAMPLE_RATE || info->sample_rate > MAX_SAMPLE_RATE) {
        snprintf(err_buf, err_sz, "invalid sample rate (%d Hz); expected %d..%d",
                 info->sample_rate, MIN_SAMPLE_RATE, MAX_SAMPLE_RATE);
        return -1;
    }
    uint16_t expected_align = (uint16_t)(info->num_channels * 2);
    if (info->block_align != expected_align) {
        snprintf(err_buf, err_sz, "invalid block_align (%u); expected %u for %dch S16_LE",
                 info->block_align, expected_align, info->num_channels);
        return -1;
    }
    uint32_t expected_brate = (uint32_t)info->sample_rate * expected_align;
    if (info->byte_rate != expected_brate) {
        snprintf(err_buf, err_sz, "invalid byte_rate (%u); expected %u",
                 info->byte_rate, expected_brate);
        return -1;
    }
    if (info->data_bytes == 0 || (info->data_bytes % expected_align) != 0) {
        snprintf(err_buf, err_sz, "invalid data size (%u bytes) for frame size %u",
                 info->data_bytes, expected_align);
        return -1;
    }
    return 0;
}

static uint32_t detect_flat_tops_s16(const int16_t *s, uint64_t n) {
    const int32_t flat_min_amp = 27571; /* -1.5 dBFS */
    uint32_t runs = 0;
    uint64_t i = 0;

    while (i < n) {
        int32_t anchor = s[i];
        int32_t abs_a = (anchor < 0) ? -anchor : anchor;
        if (abs_a < flat_min_amp) { i++; continue; }

        uint64_t j = i + 1;
        uint32_t exact_cnt = 1;
        while (j < n) {
            int32_t cur = s[j];
            if ((anchor > 0 && cur > 0) || (anchor < 0 && cur < 0)) {
                int32_t diff = cur - anchor;
                if (diff < 0) diff = -diff;
                if (diff <= 1) {
                    if (cur == anchor) exact_cnt++;
                    j++;
                    continue;
                }
            }
            break;
        }
        uint64_t len = j - i;
        if (len >= 4) {
            int is_plateau = 0;
            if (exact_cnt >= 6) {
                is_plateau = 1;
            } else {
                int32_t entry_slope = (i > 0) ? abs((int32_t)s[i] - (int32_t)s[i - 1]) : 0;
                int32_t exit_slope  = (j < n) ? abs((int32_t)s[j] - (int32_t)s[j - 1]) : 0;
                if (entry_slope >= 8 || exit_slope >= 8) is_plateau = 1;
            }
            if (is_plateau) runs++;
        }
        i = j;
    }
    return runs;
}

static void print_usage(const char *prog) {
    fprintf(stderr,
        "Usage: %s <wav_file> --mic-ch <i0,i1,...> --ref-ch <j0,j1,...|none> [options]\n"
        "Required (explicit arbitrary channel index mapping; no default CH0/CH1 assumption):\n"
        "  --mic-ch <list>     Comma-separated 0-based PCM channel indices for physical MICs (e.g. 0,1,2,3,4,5 or 2,3)\n"
        "  --ref-ch <list>     Comma-separated 0-based PCM channel indices for Loopback REFs (e.g. 6,7 or 0,1 or none)\n"
        "Options:\n"
        "  --target <dBFS>     Headroom target peak dBFS (default: -3.0)\n"
        "  --trim <sec>        Trim head & tail transient seconds (default: 0.3)\n"
        "  --thd <0|1>         Enable 1kHz Goertzel THD analysis (default: 0)\n"
        "  --split <dir>       Split multi-channel WAV into per-channel raw S16_LE PCM files\n"
        "  --csv-summary <f>   Append summary CSV row to file <f>\n"
        "  --csv-channels <f>  Append per-channel CSV rows to file <f>\n"
        "  --label <name>      Label for CSV rows (default: wav filename)\n"
        "  --gain <str>        Hardware gain label for CSV rows (default: N/A)\n",
        prog);
}

int main(int argc, char **argv) {
    if (argc < 2) {
        print_usage(argv[0]);
        return 1;
    }

    const char *wav_path = argv[1];
    const char *mic_spec = NULL;
    const char *ref_spec = NULL;
    double target_db = -3.0;
    double trim_sec = 0.3;
    int check_thd = 0;
    const char *split_dir = NULL;
    const char *csv_summary = NULL;
    const char *csv_channels = NULL;
    const char *row_label = wav_path;
    const char *gain_label = "N/A";

    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--mic-ch") == 0 && i + 1 < argc) mic_spec = argv[++i];
        else if (strcmp(argv[i], "--ref-ch") == 0 && i + 1 < argc) ref_spec = argv[++i];
        else if (strcmp(argv[i], "--target") == 0 && i + 1 < argc) target_db = atof(argv[++i]);
        else if (strcmp(argv[i], "--trim") == 0 && i + 1 < argc) trim_sec = atof(argv[++i]);
        else if (strcmp(argv[i], "--thd") == 0 && i + 1 < argc) check_thd = atoi(argv[++i]);
        else if (strcmp(argv[i], "--split") == 0 && i + 1 < argc) split_dir = argv[++i];
        else if (strcmp(argv[i], "--csv-summary") == 0 && i + 1 < argc) csv_summary = argv[++i];
        else if (strcmp(argv[i], "--csv-channels") == 0 && i + 1 < argc) csv_channels = argv[++i];
        else if (strcmp(argv[i], "--label") == 0 && i + 1 < argc) row_label = argv[++i];
        else if (strcmp(argv[i], "--gain") == 0 && i + 1 < argc) gain_label = argv[++i];
        else {
            fprintf(stderr, "Error: unknown or incomplete option '%s'\n", argv[i]);
            print_usage(argv[0]);
            return 1;
        }
    }

    if (!mic_spec || !ref_spec) {
        fprintf(stderr, "Error: explicit --mic-ch and --ref-ch channel mapping required (cannot assume default channel positions). Refusing formal evaluation.\n");
        return 2;
    }

    int mic_list[MAX_CH], ref_list[MAX_CH];
    int mic_cnt = 0, ref_cnt = 0;
    if (parse_ch_list(mic_spec, 0, mic_list, MAX_CH, &mic_cnt) != 0) {
        fprintf(stderr, "Error: invalid --mic-ch list '%s'.\n", mic_spec);
        return 2;
    }
    if (parse_ch_list(ref_spec, 1, ref_list, MAX_CH, &ref_cnt) != 0) {
        fprintf(stderr, "Error: invalid --ref-ch list '%s'.\n", ref_spec);
        return 2;
    }

    FILE *fp = fopen(wav_path, "rb");
    if (!fp) { perror("Error: fopen"); return 3; }

    wav_info_t winfo;
    char err_buf[256];
    if (parse_wav_s16le(fp, &winfo, err_buf, sizeof(err_buf)) != 0) {
        fprintf(stderr, "Error: invalid/unsupported WAV '%s': %s\n", wav_path, err_buf);
        fclose(fp);
        return 4;
    }

    int nch = winfo.num_channels;
    ch_role_t roles[MAX_CH];
    for (int c = 0; c < MAX_CH; c++) roles[c] = ROLE_UNUSED;

    for (int i = 0; i < mic_cnt; i++) {
        int c = mic_list[i];
        if (c < 0 || c >= nch) {
            fprintf(stderr, "Error: --mic-ch index %d out of range for %d-channel WAV.\n", c, nch);
            fclose(fp);
            return 2;
        }
        if (roles[c] != ROLE_UNUSED) {
            fprintf(stderr, "Error: duplicate channel index %d in --mic-ch.\n", c);
            fclose(fp);
            return 2;
        }
        roles[c] = ROLE_MIC;
    }
    for (int i = 0; i < ref_cnt; i++) {
        int c = ref_list[i];
        if (c < 0 || c >= nch) {
            fprintf(stderr, "Error: --ref-ch index %d out of range for %d-channel WAV.\n", c, nch);
            fclose(fp);
            return 2;
        }
        if (roles[c] != ROLE_UNUSED) {
            fprintf(stderr, "Error: channel index %d overlaps or duplicates between MIC and REF.\n", c);
            fclose(fp);
            return 2;
        }
        roles[c] = ROLE_REF;
    }

    int sr = winfo.sample_rate;
    uint64_t total_frames = winfo.data_bytes / (uint64_t)(nch * 2);

    int16_t *pcm = (int16_t *)malloc(winfo.data_bytes);
    if (!pcm) {
        fprintf(stderr, "Error: out of memory allocating %u bytes\n", winfo.data_bytes);
        fclose(fp);
        return 5;
    }
    if (fseek(fp, (long)winfo.data_offset, SEEK_SET) != 0 ||
        fread(pcm, 1, winfo.data_bytes, fp) != winfo.data_bytes) {
        fprintf(stderr, "Error: failed to read %u PCM bytes from '%s'\n", winfo.data_bytes, wav_path);
        free(pcm);
        fclose(fp);
        return 4;
    }
    fclose(fp);

    if (split_dir) {
        for (int c = 0; c < nch; c++) {
            char outp[512];
            const char *tag = (roles[c] == ROLE_MIC) ? "mic" : (roles[c] == ROLE_REF) ? "ref" : "unused";
            snprintf(outp, sizeof(outp), "%s/ch%d_%s.pcm", split_dir, c, tag);
            FILE *ofp = fopen(outp, "wb");
            if (ofp) {
                for (uint64_t f = 0; f < total_frames; f++) {
                    int16_t s = pcm[f * nch + c];
                    fwrite(&s, sizeof(int16_t), 1, ofp);
                }
                fclose(ofp);
            }
        }
    }

    uint64_t trim_frames = (trim_sec > 0.0) ? (uint64_t)(trim_sec * sr) : 0;
    uint64_t f_start = (trim_frames * 2 < total_frames) ? trim_frames : 0;
    uint64_t f_end   = (trim_frames * 2 < total_frames) ? (total_frames - trim_frames) : total_frames;
    uint64_t n = f_end - f_start;

    int16_t *ch_s16 = (int16_t *)malloc(n * sizeof(int16_t));
    double  *ch_dbl = (double  *)malloc(n * sizeof(double));
    if (!ch_s16 || !ch_dbl) {
        fprintf(stderr, "Error: out of memory\n");
        free(ch_s16); free(ch_dbl); free(pcm);
        return 5;
    }

    double near_fs_norm = pow(10.0, -0.5 / 20.0);

    printf("FILE=%s FMT=S16_LE SR=%d CH=%d FRAMES=%llu ANALYZED=%llu DUR=%.2fs TOPOLOGY=%dMIC+%dREF MIC_CH=[%s] REF_CH=[%s]\n",
           wav_path, sr, nch,
           (unsigned long long)total_frames, (unsigned long long)n,
           (double)total_frames / sr, mic_cnt, ref_cnt, mic_spec, ref_spec);

    ch_stat_t stats[MAX_CH];
    double max_mic_pk = -120.0;
    int loudest_mic = -1;
    uint64_t total_mic_clips = 0;
    uint32_t max_mic_consec = 0;
    uint32_t total_mic_flattops = 0;
    int all_mics_clip_pass = 1;
    int all_mics_headroom_pass = 1;
    int all_mics_waveform_pass = 1;

    for (int c = 0; c < nch; c++) {
        ch_stat_t *st = &stats[c];
        memset(st, 0, sizeof(*st));
        st->ch = c;
        st->role = roles[c];
        st->frames = n;

        double sum_raw = 0.0, sum_sq_norm = 0.0;
        int32_t pk = 0;
        uint32_t consec = 0;

        for (uint64_t i = 0; i < n; i++) {
            int16_t s16 = pcm[(f_start + i) * nch + c];
            ch_s16[i] = s16;
            int32_t s = (int32_t)s16;
            int32_t a = (s < 0) ? -s : s;
            if (a > pk) pk = a;

            double norm = (double)s / S16_FULL_SCALE;
            ch_dbl[i] = norm;
            sum_raw += (double)s;
            sum_sq_norm += norm * norm;

            if (a >= S16_CLIP_THR) {
                st->clip_cnt++;
                consec++;
                if (consec > st->max_consec_fs) st->max_consec_fs = consec;
            } else {
                consec = 0;
            }
            if (fabs(norm) >= near_fs_norm) st->near_fs_cnt++;
        }

        st->flat_top_runs = detect_flat_tops_s16(ch_s16, n);
        st->peak_raw = pk;
        double pk_norm = (double)pk / S16_FULL_SCALE;
        st->peak_dbfs = (pk_norm > 0.0) ? 20.0 * log10(pk_norm) : -120.0;
        double rms_norm = sqrt(sum_sq_norm / (double)n);
        st->rms_raw = rms_norm * S16_FULL_SCALE;
        st->rms_dbfs = (rms_norm > 0.0) ? 20.0 * log10(rms_norm) : -120.0;
        st->dc_offset_raw = sum_raw / (double)n;
        st->dc_pct = (st->dc_offset_raw / S16_FULL_SCALE) * 100.0;
        st->crest_db = st->peak_dbfs - st->rms_dbfs;
        st->clip_ratio = (double)st->clip_cnt / (double)n;

        st->f1k_db = -120.0;
        st->thd_db = -120.0;
        if (check_thd && sr >= 8000 && n >= 4096) {
            size_t wn = (n > 16384) ? 16384 : (size_t)n;
            size_t woff = (size_t)((n - wn) / 2);
            double f1 = goertzel_mag_db(ch_dbl + woff, wn, sr, 1000.0);
            double h_pow = 0.0;
            for (int h = 2; h <= 5; h++) {
                double fh = 1000.0 * h;
                if (fh < sr * 0.48) {
                    double hdb = goertzel_mag_db(ch_dbl + woff, wn, sr, fh);
                    double hlin = pow(10.0, hdb / 20.0);
                    h_pow += hlin * hlin;
                }
            }
            double f1_lin = pow(10.0, f1 / 20.0);
            st->f1k_db = f1;
            st->thd_db = 20.0 * log10((sqrt(h_pow) + 1e-12) / (f1_lin + 1e-12));
        }

        st->clip_pass     = (st->clip_cnt == 0) ? 1 : 0;
        st->headroom_pass = (st->peak_dbfs <= target_db) ? 1 : 0;
        st->waveform_pass = (st->flat_top_runs == 0 && st->max_consec_fs == 0) ? 1 : 0;
        st->final_pass    = (st->clip_pass && st->headroom_pass && st->waveform_pass) ? 1 : 0;

        /* Aggregate ONLY explicitly mapped MIC channels */
        if (st->role == ROLE_MIC) {
            if (st->peak_dbfs > max_mic_pk) {
                max_mic_pk = st->peak_dbfs;
                loudest_mic = c;
            }
            total_mic_clips += st->clip_cnt;
            if (st->max_consec_fs > max_mic_consec) max_mic_consec = st->max_consec_fs;
            total_mic_flattops += st->flat_top_runs;
            if (!st->clip_pass)     all_mics_clip_pass = 0;
            if (!st->headroom_pass) all_mics_headroom_pass = 0;
            if (!st->waveform_pass) all_mics_waveform_pass = 0;
        }

        printf("CH%d(%s): peak=%5d (%6.2f dBFS) rms=%7.1f (%6.2f dBFS) dc=%+7.4f%% crest=%5.2fdB clip=%llu(%.4f%%) consec=%u flat=%u nearFS=%llu",
               c, role_str(st->role),
               st->peak_raw, st->peak_dbfs, st->rms_raw, st->rms_dbfs,
               st->dc_pct, st->crest_db,
               (unsigned long long)st->clip_cnt, st->clip_ratio * 100.0,
               st->max_consec_fs, st->flat_top_runs,
               (unsigned long long)st->near_fs_cnt);
        if (check_thd) printf(" f1k=%6.2fdB thd=%6.2fdB", st->f1k_db, st->thd_db);
        if (st->role == ROLE_MIC) {
            printf(" [CLIP=%s HEADROOM=%s WAVE=%s]\n",
                   st->clip_pass ? "PASS" : "FAIL",
                   st->headroom_pass ? "PASS" : "FAIL",
                   st->waveform_pass ? "PASS" : "FAIL");
        } else if (st->role == ROLE_REF) {
            printf(" [REF_ONLY]\n");
        } else {
            printf(" [UNUSED]\n");
        }
    }

    int final_pass = (all_mics_clip_pass && all_mics_headroom_pass && all_mics_waveform_pass) ? 1 : 0;

    printf("SUMMARY: topology=%dMIC+%dREF loudest_mic=CH%d max_mic_peak=%.2f dBFS total_mic_clips=%llu max_mic_consec=%u total_mic_flattops=%u target=%.2f dBFS\n",
           mic_cnt, ref_cnt, loudest_mic, max_mic_pk,
           (unsigned long long)total_mic_clips, max_mic_consec, total_mic_flattops, target_db);
    printf("CLIPPING_RESULT=%s\n", all_mics_clip_pass ? "PASS" : "FAIL");
    printf("HEADROOM_RESULT=%s\n", all_mics_headroom_pass ? "PASS" : "FAIL");
    printf("WAVEFORM_RESULT=%s\n", all_mics_waveform_pass ? "PASS" : "FAIL");
    printf("FINAL_RESULT=%s\n",    final_pass ? "PASS" : "FAIL");

    if (csv_summary) {
        struct stat sb;
        int need_hdr = (stat(csv_summary, &sb) != 0 || sb.st_size == 0);
        FILE *cfp = fopen(csv_summary, "a");
        if (cfp) {
            if (need_hdr) {
                fprintf(cfp, "label,hw_gain,sample_rate,topology,mic_ch_map,ref_ch_map,loudest_mic,max_mic_peak_dbfs,total_mic_clips,max_mic_consec_fs,total_mic_flattops,target_dbfs,ref_summary,CLIPPING_RESULT,HEADROOM_RESULT,WAVEFORM_RESULT,FINAL_RESULT\n");
            }
            char ref_sum[512];
            ref_sum[0] = '\0';
            if (ref_cnt == 0) {
                snprintf(ref_sum, sizeof(ref_sum), "none");
            } else {
                size_t off = 0;
                for (int i = 0; i < ref_cnt && off + 48 < sizeof(ref_sum); i++) {
                    int rc = ref_list[i];
                    off += (size_t)snprintf(ref_sum + off, sizeof(ref_sum) - off,
                                            "%sCH%d:%.2f/%.2f",
                                            (i > 0) ? ";" : "", rc,
                                            stats[rc].peak_dbfs, stats[rc].rms_dbfs);
                }
            }
            fprintf(cfp, "%s,%s,%d,%dMIC+%dREF,\"%s\",\"%s\",CH%d,%.2f,%llu,%u,%u,%.2f,\"%s\",%s,%s,%s,%s\n",
                    row_label, gain_label, sr, mic_cnt, ref_cnt, mic_spec, ref_spec,
                    loudest_mic, max_mic_pk,
                    (unsigned long long)total_mic_clips, max_mic_consec, total_mic_flattops,
                    target_db, ref_sum,
                    all_mics_clip_pass ? "PASS" : "FAIL",
                    all_mics_headroom_pass ? "PASS" : "FAIL",
                    all_mics_waveform_pass ? "PASS" : "FAIL",
                    final_pass ? "PASS" : "FAIL");
            fclose(cfp);
        }
    }

    if (csv_channels) {
        struct stat sb;
        int need_hdr = (stat(csv_channels, &sb) != 0 || sb.st_size == 0);
        FILE *cfp = fopen(csv_channels, "a");
        if (cfp) {
            if (need_hdr) {
                fprintf(cfp, "label,hw_gain,channel,role,peak_raw,peak_dbfs,rms_raw,rms_dbfs,dc_pct,crest_db,clip_cnt,clip_ratio_pct,max_consec_fs,flat_top_runs,near_fs_cnt,f1k_db,thd_db,CLIPPING_RESULT,HEADROOM_RESULT,WAVEFORM_RESULT\n");
            }
            for (int c = 0; c < nch; c++) {
                ch_stat_t *st = &stats[c];
                const char *r_c = (st->role == ROLE_MIC) ? (st->clip_pass ? "PASS" : "FAIL") : (st->role == ROLE_REF ? "REF_ONLY" : "UNUSED");
                const char *r_h = (st->role == ROLE_MIC) ? (st->headroom_pass ? "PASS" : "FAIL") : (st->role == ROLE_REF ? "REF_ONLY" : "UNUSED");
                const char *r_w = (st->role == ROLE_MIC) ? (st->waveform_pass ? "PASS" : "FAIL") : (st->role == ROLE_REF ? "REF_ONLY" : "UNUSED");
                fprintf(cfp, "%s,%s,CH%d,%s,%d,%.2f,%.1f,%.2f,%.4f,%.2f,%llu,%.4f,%u,%u,%llu,%.2f,%.2f,%s,%s,%s\n",
                        row_label, gain_label, c, role_str(st->role),
                        st->peak_raw, st->peak_dbfs, st->rms_raw, st->rms_dbfs,
                        st->dc_pct, st->crest_db,
                        (unsigned long long)st->clip_cnt, st->clip_ratio * 100.0,
                        st->max_consec_fs, st->flat_top_runs,
                        (unsigned long long)st->near_fs_cnt,
                        st->f1k_db, st->thd_db,
                        r_c, r_h, r_w);
            }
            fclose(cfp);
        }
    }

    free(ch_s16);
    free(ch_dbl);
    free(pcm);
    return final_pass ? 0 : 10;
}
