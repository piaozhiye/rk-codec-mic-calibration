# Rockchip RK3308B Codec MIC 硬件增益自动标定报告（V2.1.2 修订版）

> **说明**：本报告为 **RK3308B EVB (`6mic+2ref`)** 单台设备的历史真机实测参考案例，**不得将其具体档位（如 `ALC=17/20/21/26`）或通道映射作为其他 Rockchip SoC 的默认配置或验收参数**。所有数据均由 V2.1.2 纯 C99 分析器（`../../tools/pcm_analyze.c`，仅 S16_LE，显式 `--mic-ch 0,1,2,3,4,5 --ref-ch 6,7`）基于原始真机录音 WAV 重新分析生成。

### 多拓扑真机验收状态矩阵（诚实记录）

| MIC + REF 拓扑 | 工具代码支持 | 单元测试覆盖（非真机） | 真机标定验收状态 | 说明 |
|---|---|---|---|---|
| `6MIC + 2REF` | 支持 | 已覆盖 | **已完成真机验证（PASS）** | RK3308B EVB 实测（`--mic-ch 0,1,2,3,4,5 --ref-ch 6,7`） |
| `2MIC + 2REF` | 支持 | 已覆盖（REF-first & 交替映射） | **尚未完成真机验证（NOT_RUN）** | 当前现场未连接 `2MIC+2REF` 硬件；严禁以单元测试代替真机 PASS |
| `1MIC + 1REF` / `4MIC + 2REF` | 支持 | 已覆盖（含 8ch TDM 未用槽位） | **尚未完成真机验证（NOT_RUN）** | 待接入对应硬件后独立标定 |

---

## 1. 设备信息与最终配置总览

| 项目 | 实测信息 |
|---|---|
| SoC / 设备型号 | `Rockchip RK3308B EVB AUDIO DDR3 V11 Board + Rockchip RK3308 RGB ExtBoard V10` |
| Codec 型号 | RK3308B 内置 8 通道 Audio Codec（4 组立体声 ADC：`Group 0 ~ Group 3`） |
| 操作系统 | `Linux rk3308-buildroot 5.10.226 #1 SMP PREEMPT aarch64`（glibc 2.38） |
| 声卡与 PCM 节点 | `card 0: rockchiprk3308v [rockchip,rk3308-vad]`；播放 `plughw:0,0`（48kHz/2ch/S16_LE），录音 `hw:0,0`（16kHz/8ch/S16_LE） |
| 显式通道映射 | `--mic-ch 0,1,2,3,4,5 --ref-ch 6,7`（`CH0~CH5` 为 6 路物理 MIC，`CH6~CH7` 为 2 路 Loopback REF） |

### 1.1 实际硬件增益、软件增益与 REF 实测电平对照

| 维度 | 配置/实测值 | 说明 |
|---|---|---|
| **SPK DAC/PA 硬件增益（固定）** | `DAC HPMIX L/R = 0 (-6.00 dB)`、`DAC LINEOUT L/R = 0 (-6.00 dB)`、`DAC HPOUT L/R = 2 (-36.00 dB)`、`Speaker Switch = on` | 标定全程锁定未变 |
| **Codec Loopback REF 硬件增益（固定）** | `ADC ALC Group 0 L/R (numid=32/33) = 12 (0.00 dB)`、`ADC MIC Group 0 Gain (numid=12/13) = 0 (0.00 dB)` | 对应 `CH6/CH7`，全程锁定 `0.00 dB` |
| **ALSA 软件增益（播放/录音/回采）** | **`0 dB`** | 直通 `plughw:0,0` / `hw:0,0`，未经过 PulseAudio 或 softvol |
| **REF 实际录音电平（1kHz 0dBFS 音源）** | `CH6 (REF0)`: Peak `-16.04 dBFS` / RMS `-19.04 dBFS`；`CH7 (REF1)`: Peak `-16.01 dBFS` / RMS `-19.07 dBFS` | 反映固定播放链路实际回采电平 |
| **REF 实际录音电平（Sweep 0dBFS 音源）** | `CH6 (REF0)`: Peak `-15.95 dBFS` / RMS `-24.64 dBFS`；`CH7 (REF1)`: Peak `-15.92 dBFS` / RMS `-24.65 dBFS` | 反映扫频全频段实际回采电平 |
| **MIC 实际硬件增益控制项与增益级** | 粗调前级：`ADC MIC Group 1/2/3 L/R Gain (numid=14~19)`（固定 `0 = 0.00 dB`）；细调级：`ADC ALC Group 1/2/3 L/R Volume (numid=34~39)`（`0~31`, `-18.0 ~ +28.5 dB`, 步进 `1.5 dB`） | 初始值 `12 (0.00 dB)`，对应 `CH0~CH5` |

### 1.2 MIC 硬件增益三档分级结论

1. **Sweep 最大不削顶增益**：`ADC ALC Group 1/2/3 = 20 (+12.00 dB)`（`CLIPPING_RESULT=PASS`, `WAVEFORM_RESULT=PASS`, `HEADROOM_RESULT=FAIL`, `FINAL_RESULT=FAIL`；扫频峰值 `-0.43 dBFS` [CH1] / `-0.73 dBFS` [CH4]，零削顶、零平顶；高 1 档 `ALC=21 [+13.50 dB]` 首次削顶 615 点）。
2. **Sweep 最大安全余量增益（Peak ≤ -3.0 dBFS）**：**`ADC ALC Group 1/2/3 = 17 (+7.50 dB)`**（`CLIPPING_RESULT=PASS`, `HEADROOM_RESULT=PASS`, `WAVEFORM_RESULT=PASS`, `FINAL_RESULT=PASS`；扫频峰值 `-4.08 dBFS`，三次重复 `-4.39 ~ -4.73 dBFS`）。
3. **实际产品推荐硬件增益**：强双讲 / AEC 场景推荐 **`ADC ALC Group 1/2/3 = 17 (+7.50 dB)`**（留有 ≥ 4 dB 全频余量）；若远场弱语音灵敏度优先，可在真实双讲验证不削顶后在 `ALC=18 ~ 19 (+9.00 ~ +10.50 dB)` 间评估。

---

## 2. 实测 6MIC + 2REF 硬件通道映射

通过阶梯增益短录（`probe_group_map.wav`，见独立 WAV 证据包）实测验证：

| PCM 通道 | 角色 | 细调硬件增益控件（`0~31`, 1.5 dB/步） | 粗调硬件增益控件（`0~3`） | 标定策略 |
|---|---|---|---|---|
| `CH0 / CH1` | MIC 0 / MIC 1 | `ADC ALC Group 1 Left/Right Volume` (`numid=34/35`) | `ADC MIC Group 1 Left/Right Gain` (`numid=14/15`) | 自动标定 |
| `CH2 / CH3` | MIC 2 / MIC 3 | `ADC ALC Group 2 Left/Right Volume` (`numid=36/37`) | `ADC MIC Group 2 Left/Right Gain` (`numid=16/17`) | 自动标定 |
| `CH4 / CH5` | MIC 4 / MIC 5 | `ADC ALC Group 3 Left/Right Volume` (`numid=38/39`) | `ADC MIC Group 3 Left/Right Gain` (`numid=18/19`) | 自动标定 |
| `CH6 / CH7` | **REF 0 / REF 1** | `ADC ALC Group 0 Left/Right Volume` (`numid=32/33`) | `ADC MIC Group 0 Left/Right Gain` (`numid=12/13`) | **锁定 `12 (0.00 dB)` / `0 (0.00 dB)`** |

---

## 3. REF 独立性实测验证（多 MIC 增益档位对比）

在相同音源、相同播放配置（`DAC HPOUT=2`）、REF Codec 控件锁定 `0.00 dB`、软件增益 `0 dB` 条件下，对比不同 MIC 硬件增益档位下的 REF 实测电平：

| 测试音源 | MIC 硬件增益 (`Group 1/2/3`) | REF 硬件增益 (`Group 0`) | `CH6 (REF0)` Peak / RMS (dBFS) | `CH7 (REF1)` Peak / RMS (dBFS) | 独立性结论 |
|---|---|---|---|---|---|
| 1kHz 正弦波 | `ALC=12 (0.00 dB)` | `12 (0.00 dB)` | `-16.01 / -19.04` | `-16.00 / -19.06` | 基准 |
| 1kHz 正弦波 | `ALC=17 (+7.50 dB)` | `12 (0.00 dB)` | `-16.04 / -19.04` | `-16.01 / -19.07` | RMS 变化 ≤ 0.01 dB，**独立** |
| 1kHz 正弦波 | `ALC=26 (+21.00 dB)` | `12 (0.00 dB)` | `-16.13 / -19.04` | `-16.10 / -19.07` | RMS 变化 ≤ 0.01 dB，**独立** |
| 20Hz–20kHz 扫频 | `ALC=17 (+7.50 dB)` | `12 (0.00 dB)` | `-15.95 / -24.64` | `-15.92 / -24.65` | 基准 |
| 20Hz–20kHz 扫频 | `ALC=20 (+12.00 dB)` | `12 (0.00 dB)` | `-15.95 / -24.64` | `-15.94 / -24.70` | Peak/RMS 变化 ≤ 0.05 dB，**独立** |
| 20Hz–20kHz 扫频 | `ALC=26 (+21.00 dB)` | `12 (0.00 dB)` | `-15.95 / -24.63` | `-15.95 / -24.68` | Peak/RMS 变化 ≤ 0.03 dB，**独立** |

---

## 4. 历史搜索与多音源复核结果（V2.1.1 四维拆分判定）

完整逐记录及逐通道数据见相对路径 CSV：[`analysis_summary.csv`](./analysis_summary.csv) 与 [`channel_metrics.csv`](./channel_metrics.csv)。

| 阶段 / 音源 | MIC 硬件增益 | 最响 MIC | Peak (dBFS) | 削顶数 | 平顶数 | `CLIPPING` | `HEADROOM` | `WAVEFORM` | `FINAL` |
|---|---|---|---|---|---|---|---|---|---|
| 基准 1kHz (10s) | `ALC=12 (0.0 dB)` | CH1 | -23.65 | 0 | 0 | PASS | PASS | PASS | **PASS** |
| 搜索 1kHz (3s) | `ALC=25 (+19.5 dB)` | CH1 | -4.41 | 0 | 0 | PASS | PASS | PASS | **PASS** |
| 搜索 1kHz (3s) | `ALC=26 (+21.0 dB)` | CH1 | -3.70 | 0 | 0 | PASS | PASS | PASS | **PASS** |
| 复核 1kHz (5s) | `ALC=26 (+21.0 dB)` | CH1 | -2.94 | 0 | 0 | PASS | FAIL | PASS | FAIL |
| 复核 Sweep (10s) | `ALC=26 (+21.0 dB)` | 全6路 | 0.00 | **15526** | 0 | **FAIL** | FAIL | FAIL | FAIL |
| 复核 白噪声 (5s) | `ALC=26 (+21.0 dB)` | CH1/CH4 | 0.00 | **3** | 0 | **FAIL** | FAIL | FAIL | FAIL |
| 边界 Sweep (10s) | `ALC=21 (+13.5 dB)` | CH1/CH4 | 0.00 | **615** | 0 | **FAIL** | FAIL | FAIL | FAIL |
| **边界 Sweep (10s)** | **`ALC=20 (+12.0 dB)`** | **CH1** | **-0.43** | **0** | **0** | **PASS** | FAIL | **PASS** | FAIL（最高零削顶档） |
| 边界 Sweep (10s) | `ALC=19 (+10.5 dB)` | CH1 | -1.55 | 0 | 0 | PASS | FAIL | PASS | FAIL |
| 边界 Sweep (10s) | `ALC=18 (+9.0 dB)` | CH4 | -1.92 | 0 | 0 | PASS | FAIL | PASS | FAIL |
| **复核 1kHz (5s)** | **`ALC=17 (+7.5 dB)`** | CH1 | -16.52 | 0 | 0 | PASS | PASS | PASS | **PASS** |
| **复核 Sweep (10s)** | **`ALC=17 (+7.5 dB)`** | **CH1** | **-4.08** | **0** | **0** | **PASS** | **PASS** | **PASS** | **PASS** |
| **复核 白噪声 (5s)** | **`ALC=17 (+7.5 dB)`** | CH3 | -13.89 | 0 | 0 | PASS | PASS | PASS | **PASS** |
| **复核 人声 (8s)** | **`ALC=17 (+7.5 dB)`** | CH1 | -19.96 | 0 | 0 | PASS | PASS | PASS | **PASS** |

---

## 5. `ALC=17 (+7.50 dB)` 三次独立重复验证（20Hz–20kHz 扫频）

| 轮次 | 证据 WAV 文件名（独立 WAV 包） | CH0 | CH1 | CH2 | CH3 | CH4 | CH5 | 削顶数 | `CLIPPING` | `HEADROOM` | `WAVEFORM` | `FINAL` |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| Repeat #1 | `repeat1_sweep_alc17.wav` | -9.45 | **-4.39** | -9.62 | -7.09 | -5.05 | -8.86 | 0 | PASS | PASS | PASS | **PASS** |
| Repeat #2 | `repeat2_sweep_alc17.wav` | -9.87 | **-4.73** | -9.80 | -7.49 | -5.65 | -9.57 | 0 | PASS | PASS | PASS | **PASS** |
| Repeat #3 | `repeat3_sweep_alc17.wav` | -9.75 | **-4.66** | -9.73 | -7.48 | -5.48 | -9.32 | 0 | PASS | PASS | PASS | **PASS** |

---

## 6. 配置脚本闭环与附件索引（相对路径）

- 应用最终标定配置脚本：[`apply_calibrated_codec.sh`](./apply_calibrated_codec.sh)（已真机验证 `Group 0 = 12`，`Group 1/2/3 = 17`，应用后重录 `post_apply_verify.wav` 四项全 `PASS`）
- 恢复原始配置脚本：[`restore_original_codec.sh`](./restore_original_codec.sh)（已真机验证恢复 `Group 0..3 = 12`）
- 原始 / 最终 Mixer 完整快照：[`original_amixer_contents.txt`](./original_amixer_contents.txt) / [`final_amixer_contents.txt`](./final_amixer_contents.txt)
- 结构化分析表：[`analysis_summary.csv`](./analysis_summary.csv) / [`channel_metrics.csv`](./channel_metrics.csv)
- C 分析器与单元测试记录（软件单测，非真机标定）：[`../../tools/pcm_analyze.c`](../../tools/pcm_analyze.c) / [`../../tests/unit_test_report.txt`](../../tests/unit_test_report.txt)
- 原始真机录音 WAV 证据包：独立交付文件 `RK3308B_Raw_WAV_Evidence_V2.1.1.zip`（含 `WAV_SHA256SUMS.txt` 校验清单）。
