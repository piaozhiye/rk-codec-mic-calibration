# Rockchip 通用 Codec MIC 硬件增益自动标定任务书 V2.1.2
> 适用于不同 Rockchip SoC（RK3308 / RK3588 / RK3576 / RK3568 / RV1126 等）、不同内置/外置 Codec 及**任意 MIC + REF 通道组合**（1MIC+1REF、2MIC+2REF、4MIC+2REF、6MIC+2REF 及其他 TDM/多通道架构，Linux / Android），面向 AI Agent 真机自动化执行。

---

## 1. 任务目标与适用范围

本任务要求 AI Agent **直接在真实 Rockchip 整机上完成 Codec MIC 硬件增益自动标定**，输出实测数据、最终配置、恢复脚本与完整报告。

**核心边界**：
- **核心任务是完成真机标定，不得把任务扩展成完整软件产品研发**，不重写音频驱动或 ALSA/TinyALSA。
- 直接复用系统现有音频工具完成播放、录音与 Codec 控件读写；逐通道分析使用随附的轻量级纯 **C99** 工具 `tools/pcm_analyze.c`（**仅支持 S16_LE**，支持任意通道索引映射，非 S16_LE 文件直接拒绝；禁止使用 C++；禁止用模拟数据或单元测试冒充真机标定）。
- **不得绑定固定 MIC 或 REF 数量**，不得假设所有平台都具有 ALC 控件，严禁将某一 SoC 的 ALC 档位、Mixer `numid`、控件名称、通道映射或增益配置写死为通用参数。

---

## 2. 平台与工具约定

Agent 需自动识别当前目标机系统（Linux 或 Android），仅针对当前实际连接的平台执行，**不得伪造未连接平台的验收结果**：

| 功能 | Rockchip Linux | Android |
|---|---|---|
| 播放 | `aplay`（直通 `plughw` / `hw`，禁止经 PulseAudio/softvol） | `tinyplay` |
| 录音 | `arecord`（直通 `hw:X,Y`，格式 `S16_LE`） | `tinycap`（格式 `S16_LE`） |
| Codec 控件 | `amixer` / ALSA Mixer Controls / 驱动信息 | `tinymix` / TinyALSA / Audio HAL 信息 |
| PCM 分析 | `tools/pcm_analyze.c`（纯 C99，仅 S16_LE，显式 `--mic-ch` / `--ref-ch`） | `tools/pcm_analyze.c`（纯 C99，仅 S16_LE） |

---

## 3. 自动识别硬件增益控制路径与任意 MIC/REF 通道映射

### 3.1 通道自动识别（强制，零默认假设）
AI Agent 必须在标定前实测识别：
- 实际录音 PCM 总通道数（支持最高 32 通道，兼容 TDM 未用时隙 `UNUSED`）；
- 物理 MIC 数量与每路 MIC 对应的精确 PCM 通道索引；
- Loopback REF 数量与每路 REF 对应的精确 PCM 通道索引。

**强制规则**：
- **严禁默认 `CH0 / CH1` 是 MIC，也严禁默认最后两个通道是 REF**（不同硬件可能为 REF 在前、MIC/REF 交替排列或 TDM 跳槽）。
- 调用 `pcm_analyze` 时必须显式传入 `--mic-ch <i0,i1,...>` 与 `--ref-ch <j0,j1,...|none>`，例如：
  - `1MIC+1REF`：`--mic-ch 0 --ref-ch 1` 或 `--mic-ch 1 --ref-ch 0`
  - `2MIC+2REF`：`--mic-ch 0,1 --ref-ch 2,3` 或 `--mic-ch 0,2 --ref-ch 1,3`
  - `4MIC+2REF`（8ch TDM）：`--mic-ch 0,1,2,3 --ref-ch 6,7`
  - `6MIC+2REF`：`--mic-ch 0,1,2,3,4,5 --ref-ch 6,7`
- **若无法实测确认通道映射，必须立即停止正式标定并报告阻塞原因**。

### 3.2 通用硬件增益路径识别
Agent 必须枚举并实测确认实际存在的硬件 MIC 输入增益控件（`ALC Gain`、`MIC PGA Gain`、`ADC Capture Gain`、`MIC Boost`、`Input Gain`、`Capture Volume` 等）：
1. 确认作用级、范围、步进、实际 dB 刻度（可获取时）、增益增大方向及对应通道。
2. 多级硬件增益时，**不得假定线性关系，不得将不同增益级控制数值简单相加代替实测**。
3. 存在自动 ALC（自动电平控制）时，固定增益测试前应先确认/固定其工作模式，不得把动态变化的 ALC 当成固定增益。
4. 若无 ALC 控件，不得判失败，应使用其他实际硬件输入增益控件完成标定；若全平台没有任何可调硬件增益，严禁以软件增益替代，排查外置 Codec/前级后输出 **`HARDWARE_GAIN_NOT_AVAILABLE`**。

---

## 4. 固定播放、REF 0dB 与 REF 独立性约束

1. **SPK DAC/PA 播放增益固定**：保持已标定值，全程不变。
2. **Codec Loopback REF 硬件增益 = `0 dB`**：ALSA/TinyALSA 软件回采与软件增益 = `0 dB`；若硬件无法设为 `0 dB`，必须如实说明限制，不得虚构成功。
3. **REF 独立性实测验证（必做）**：同一音源、同一播放电平与配置下，在至少两个不同 MIC 硬件增益档位下分别录制，对比实际映射 REF 通道的 Peak、RMS 及 REF Codec 控件，确认 REF 恒定且控件为 `0 dB`。
4. **独立统计与最严边界判定**：所有 MIC 通道独立分析，以**最先达到削顶边界或安全余量边界的 MIC 通道**作为增益上限依据；REF 通道独立分析，绝不参与 MIC 增益合格率计算。

---

## 5. 增益搜索与四维拆分判定

### 5.1 增益搜索逻辑
- 动态获取当前硬件 `[min, max, step, current]`，禁止写死其他平台档位。
- 实测增益方向与相邻档位电平变化，**确认单调性**：单调时采用二分搜索 + 边界扫描；非单调或存在自动增益控制时逐档扫描。
- 每档均需核验 SPK 不变、REF `0 dB`、软件增益 `0 dB`，播放相同 Sweep 音源同步录制并记录。

### 5.2 四维独立判定
必须分别输出：
- **`CLIPPING_RESULT`**：所有已映射 MIC 通道无数字满量程削顶（`clip_cnt == 0`）。
- **`HEADROOM_RESULT`**：所有已映射 MIC 通道 `Peak ≤ 目标阈值`（默认 `-3.0 dBFS`）。
- **`WAVEFORM_RESULT`**：平顶检测通过且无已确认波形异常。
- **`FINAL_RESULT`**：以上三项全为 `PASS` 时为 `PASS`。

允许零削顶但安全余量不合格的档位单独报告，不得混淆。

---

## 6. 报告、证据与多拓扑真机验收要求

1. 报告中**禁止出现本机 `file://` 绝对路径**，统一使用相对路径；原始 WAV 独立打包并附 SHA256 清单；同步提供 `analysis_summary.csv` 与 `channel_metrics.csv`。
2. 明确区分**实际硬件增益**、**软件增益（0 dB）**与 **REF 实际录音电平**；输出三档分级结论（Sweep 最大不削顶增益 / Sweep 最大安全余量增益 / 实际产品推荐硬件增益）。
3. **多拓扑真机验收要求**：
   - 至少需在真实硬件上分别验证 **`2MIC + 2REF`** 与 **`6MIC + 2REF`**；
   - **若当前缺少对应组合的硬件，必须在报告中如实记录“尚未完成该组合的真机验证”，严禁使用模拟测试或软件单元测试代替真机 PASS**。
4. `examples/rk3308_6mic_2ref/` 仅作为 RK3308B 单机历史参考案例，严禁直接套用到其他 SoC。
