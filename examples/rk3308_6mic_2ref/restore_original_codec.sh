#!/bin/sh
# Restore original RK3308B Codec ADC gain configuration (pre-calibration)
# Target: card 0 (rockchip,rk3308-vad)

for id in 32 33 34 35 36 37 38 39; do
    amixer -c 0 cset numid=$id 12 >/dev/null  # ADC ALC Group 0..3 Left/Right = 12 (0.00 dB)
done
for id in 12 13 14 15 16 17 18 19; do
    amixer -c 0 cset numid=$id 0 >/dev/null   # ADC MIC Group 0..3 Left/Right Gain = 0 (0.00 dB)
done

# Optional full state restore via alsactl if available:
# alsactl -f /userdata/cal_rec/original_asound.state restore 0

echo "Restored original RK3308 ADC gain: Group 0..3 ALC=12 (0.00 dB), MIC Gain=0 (0.00 dB)."
