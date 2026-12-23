# Rockchip Codec MIC 硬件增益自动标定套件（V2.1.2）

面向 **Rockchip 全系列 SoC**（RK3308 / RK3588 / RK3576 / RK3568 / RV1126 等）、不同内置/外置 Codec 以及 **任意 MIC + REF 通道组合**（`1MIC+1REF`、`2MIC+2REF`、`4MIC+2REF`、`6MIC+2REF` 及其他多通道/TDM 架构，支持 Linux / Android）的真机 MIC 硬件增益标定套件。

---

## 1. 适用前提

在开始标定前，请确保已满足以下条件：
1. 目标开发板已通过 **ADB** 或 **SSH** 连接宿主机，且 `amixer / aplay / arecord`（Linux）或 `tinymix / tinyplay / tinycap`（Android）可用。
2. **喇叭最大不失真播放音量已完成标定并固定**（标定全程不调整 SPK DAC/PA 增益）。
3. 宿主机已安装 `gcc`（用于编译轻量级纯 C99 分析器 `tools/pcm_analyze.c`，零第三方依赖）。
4. 已准备 4 类测试音源（建议 48kHz / S16_LE）：
   - **1kHz 正弦波**（5s，快速收敛与 THD 检查）
   - **全频扫频 Sweep**（如 `20Hz–20kHz` 10s，核心共振峰边界搜索）
   - **白噪声**（5s，宽带动态复核）
   - **实际人声**（8s，真实拾音复核）

---

## 2. 使用方式一：交给 AI Agent 自动完成真机标定（推荐）

直接将本仓库目录与任务书 [`Rockchip_Codec_MIC_Auto_Calibration_Task_V2.1.2.md`](./Rockchip_Codec_MIC_Auto_Calibration_Task_V2.1.2.md) 提供给 AI Agent，可参考如下提示词启动：

```text
请严格按照 Rockchip_Codec_MIC_Auto_Calibration_Task_V2.1.2.md 的流程，
使用本仓库 tools/pcm_analyze.c，对当前 ADB 连接的 Rockchip 设备执行 Codec MIC 硬件增益自动标定。
测试音源位于：<你的测试音源目录>
要求：
1. 先识别实际 Codec 硬件增益路径与 MIC/REF 通道映射（不要默认 CH0/CH1 或套用 RK3308 参数）；
2. 保持 SPK 播放配置不变、Loopback REF 硬件与软件增益均为 0dB；
3. 输出三档硬件增益结论、REF 独立性验证、分析 CSV、应用/恢复脚本与 Markdown 报告。
```

---

## 3. 使用方式二：手动编译与运行 PCM 分析器

### 3.1 编译并运行单元测试（15 项）
```bash
# 编译分析器并运行 15 项纯 C99 单元测试（单测仅验证分析算法，不代表真机标定）
./tests/run_tests.sh
```
若只需单独编译分析器：
```bash
./tools/build_analyzer.sh
# 生成 ./tools/pcm_analyze
```

### 3.2 分析多通道 S16_LE 录音 WAV
> **强制要求**：仅支持 **S16_LE** 格式 WAV（非 S16_LE 或损坏 WAV 直接拒绝）；必须显式传入 **`--mic-ch`** 与 **`--ref-ch`**，程序绝不默认 `CH0/CH1` 为 MIC 或末尾通道为 REF。

```bash
# 示例 1：6MIC + 2REF（CH0~5 为 MIC，CH6~7 为 REF）
./tools/pcm_analyze rec.wav \
  --mic-ch 0,1,2,3,4,5 --ref-ch 6,7 \
  --target -3.0 --trim 0.3 --thd 0

# 示例 2：2MIC + 2REF（REF 在前：CH0~1 为 REF，CH2~3 为 MIC）
./tools/pcm_analyze rec.wav --mic-ch 2,3 --ref-ch 0,1 --target -3.0 --trim 0.3

# 示例 3：2MIC + 2REF（MIC/REF 交替排列）
./tools/pcm_analyze rec.wav --mic-ch 0,2 --ref-ch 1,3 --target -3.0 --trim 0.3

# 示例 4：1MIC + 1REF
./tools/pcm_analyze rec.wav --mic-ch 0 --ref-ch 1 --target -3.0 --trim 0.3

# 示例 5：4MIC + 2REF（8ch TDM，CH4~5 为未用槽位自动标为 UNUSED）
./tools/pcm_analyze rec.wav --mic-ch 0,1,2,3 --ref-ch 6,7 --target -3.0 --trim 0.3

# 示例 6：导出汇总 CSV、逐通道 CSV 并拆分单通道原始 PCM
./tools/pcm_analyze rec.wav \
  --mic-ch 0,1,2,3,4,5 --ref-ch 6,7 \
  --target -3.0 --trim 0.3 --thd 1 \
  --label "sweep_gain17" --gain "ALC=17(+7.5dB)" \
  --csv-summary analysis_summary.csv \
  --csv-channels channel_metrics.csv \
  --split ./split_pcm
```

### 3.3 常用参数说明

| 参数 | 必填 | 说明 |
|---|---|---|
| `--mic-ch <list>` | 是 | 物理 MIC 的 0-based 通道索引列表（如 `0,1,2,3,4,5`） |
| `--ref-ch <list\|none>` | 是 | Loopback REF 的 0-based 通道索引列表（如 `6,7`），无 REF 时写 `none` |
| `--target <dBFS>` | 否 | 安全余量峰值上限，默认 `-3.0` |
| `--trim <sec>` | 否 | 裁切首尾瞬态秒数，默认 `0.3` |
| `--thd <0\|1>` | 否 | 是否开启 1kHz Goertzel 谐波失真计算（仅 1kHz 正弦波开启），默认 `0` |
| `--csv-summary <file>` | 否 | 追加写入汇总指标 CSV |
| `--csv-channels <file>` | 否 | 追加写入逐通道指标 CSV |
| `--split <dir>` | 否 | 拆分导出分通道原始 S16_LE `.pcm` 文件 |

### 3.4 如何看懂四维判定输出
分析器将“削顶”与“安全余量”彻底解耦，避免单一 PASS/FAIL 混淆：
- **`CLIPPING_RESULT`**：全部已映射 MIC 通道无数字满量程削顶（`clip_cnt == 0`）
- **`HEADROOM_RESULT`**：全部已映射 MIC 通道 `Peak ≤ --target`（默认 `-3.0 dBFS`）
- **`WAVEFORM_RESULT`**：平顶检测通过（`flat_top_runs == 0`）且无连续满量程异常
- **`FINAL_RESULT`**：上述三项全部 `PASS` 时为 `PASS`

> 典型场景：某档位扫频零削顶但峰值达到 `-0.43 dBFS`，会输出 `CLIPPING_RESULT=PASS`、`WAVEFORM_RESULT=PASS`、`HEADROOM_RESULT=FAIL`、`FINAL_RESULT=FAIL`，用于明确区分**“Sweep 最大不削顶增益”**与**“Sweep 最大安全余量增益（≤ -3 dBFS）”**。

---

## 4. 目录结构

```text
.
├── README.md                                       # 本使用指南
├── Rockchip_Codec_MIC_Auto_Calibration_Task_V2.1.2.md # 跨 SoC AI Agent 通用标定任务书
├── tools/
│   ├── pcm_analyze.c                               # 纯 C99 分析器源码（仅 S16_LE）
│   └── build_analyzer.sh                           # 编译脚本
├── tests/
│   ├── test_pcm_analyze.c                          # 15 项纯 C99 单元测试源码
│   ├── run_tests.sh                                # 一键编译并运行单元测试
│   └── unit_test_report.txt                        # 单元测试执行记录
└── examples/
    └── rk3308_6mic_2ref/                           # RK3308B 单机历史参考案例（切勿套用到其他 SoC）
        ├── RK3308_MIC_Calibration_Report.md        # 真机标定报告示例
        ├── analysis_summary.csv                    # 汇总 CSV
        ├── channel_metrics.csv                     # 逐通道 CSV
        ├── apply_calibrated_codec.sh               # 应用标定增益脚本
        ├── restore_original_codec.sh               # 恢复原始增益脚本
        ├── original_amixer_contents.txt            # 标定前 Mixer 快照
        └── final_amixer_contents.txt               # 标定后 Mixer 快照
```

> **提示**：原始大体积真机录音 WAV 不直接提交到代码仓库，而是作为独立证据包（如 `RK3308B_Raw_WAV_Evidence_V2.1.1.zip`，含 `WAV_SHA256SUMS.txt`）单独归档交付。

---

## 5. 授权协议（License）

本项目采用 **MIT License**，详见 [`LICENSE`](./LICENSE)。
