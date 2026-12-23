#!/bin/sh
# Apply calibrated RK3308B Codec MIC ADC gain (6mic + 2ref)
# Playback controls are NOT modified; Loopback REF (Group 0) stays at 0.00 dB.
# Target: RK3308B EVB (card 0: rockchip,rk3308-vad)

# Loopback REF (CH6/CH7 -> Group 0): 0.00 dB
amixer -c 0 cset numid=32 12 >/dev/null   # ADC ALC Group 0 Left  = 12 (0.00 dB)
amixer -c 0 cset numid=33 12 >/dev/null   # ADC ALC Group 0 Right = 12 (0.00 dB)
amixer -c 0 cset numid=12 0  >/dev/null   # ADC MIC Group 0 Left Gain  = 0 (0.00 dB)
amixer -c 0 cset numid=13 0  >/dev/null   # ADC MIC Group 0 Right Gain = 0 (0.00 dB)

# 6 MICs (CH0..CH5 -> Group 1/2/3): +7.50 dB (max non-clipping across 20Hz-20kHz sweep + noise + 1kHz + voice)
for id in 34 35 36 37 38 39; do
    amixer -c 0 cset numid=$id 17 >/dev/null  # ADC ALC Group 1/2/3 Left/Right = 17 (+7.50 dB)
done
for id in 14 15 16 17 18 19; do
    amixer -c 0 cset numid=$id 0 >/dev/null   # ADC MIC Group 1/2/3 Left/Right Gain = 0 (0.00 dB)
done

echo "Applied calibrated RK3308 MIC gain: Group 1/2/3 ALC=17 (+7.50 dB), REF Group 0 ALC=12 (0.00 dB)."
