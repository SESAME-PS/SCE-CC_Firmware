#!/bin/bash
# clk7.sh [ELF] : read the CM7 clock values and the real clocks over SWD (first test T2 of the spec cm7_hal_tick).
# Reads over SWD (ST-LINK, AP0 = CM7, hot plug, no halt):
#  - the CM7 variables SystemCoreClock and SystemD2Clock,
#  - the TIM5 prescaler and period (the CM7 HAL time base),
#  - the RCC registers, and calculates the real clocks from them.
# Passes if the CM7 variables are the real clocks and TIM5 counts at 1 MHz.
ROOT=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
ELF=${1:-$ROOT/CM7/Release_Combined/SCE-CC_Firmware_CM7.elf}
T=$(ls -d /opt/st/stm32cubeide_*/plugins/com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32.14.3*/tools/bin | head -1)
CLI=${STM32_PROG:-$(ls /opt/stm32cubeprog/bin/STM32_Programmer_CLI /opt/st/stm32cubeide_*/plugins/*cubeprogrammer.linux64*/tools/bin/STM32_Programmer_CLI 2>/dev/null | head -1)}
sym() { echo 0x$("$T/arm-none-eabi-nm" "$ELF" | awk -v s="$1" '$3==s{print $1}'); }
rd() { timeout 60 "$CLI" -c port=SWD mode=HOTPLUG ap=0 -r32 "$1" 1 2>&1 | sed 's/\x1b\[[0-9;]*m//g' | grep "^0x" | awk '{print $3}'; }
echo "# clk7.sh $(date -Iseconds)"
args=()
for a in $(sym SystemCoreClock) $(sym SystemD2Clock) \
         0x40000C28 0x40000C2C \
         0x58024400 0x58024410 0x58024418 0x5802441C 0x58024428 0x58024430; do
  v=$(rd $a); [ -z "$v" ] && { echo "read error at $a"; exit 1; }
  args+=("$v")
done
python3 - "${args[@]}" <<'EOF'
import sys
v = [int(x, 16) for x in sys.argv[1:]]
scc, d2c, psc, arr, cr, cfgr, d1cfgr, d2cfgr, pllcksel, pll1divr = v
HSE = 25_000_000
hsi = 64_000_000 >> ((cr >> 3) & 3)
src = pllcksel & 3
fin = {0: hsi, 1: 4_000_000, 2: HSE}.get(src, 0)
divm1 = (pllcksel >> 4) & 0x3F
divn1 = (pll1divr & 0x1FF) + 1
divp1 = ((pll1divr >> 9) & 0x7F) + 1
pll1p = fin * divn1 // divm1 // divp1 if divm1 else 0
sws = (cfgr >> 3) & 7
sysclk = {0: hsi, 1: 4_000_000, 2: HSE, 3: pll1p}[sws]
def ahbdiv(x):   # D1CPRE and HPRE: 0-7 = /1, 8 = /2 ... 15 = /512
    return 1 if x < 8 else [2, 4, 8, 16, 64, 128, 256, 512][x - 8]
def apbdiv(x):   # D2PPRE1: 0-3 = /1, 4 = /2 ... 7 = /16
    return 1 if x < 4 else [2, 4, 8, 16][x - 4]
core = sysclk // ahbdiv((d1cfgr >> 8) & 0xF)
hclk = core // ahbdiv(d1cfgr & 0xF)
p1div = apbdiv((d2cfgr >> 4) & 7)
pclk1 = hclk // p1div
timpre = (cfgr >> 15) & 1
if p1div == 1: tim = hclk
elif timpre == 0: tim = 2 * pclk1
else: tim = hclk if p1div <= 4 else 4 * pclk1
cnt = tim / (psc + 1)
print(f"RCC: CR=0x{cr:08X} CFGR=0x{cfgr:08X} D1CFGR=0x{d1cfgr:08X} D2CFGR=0x{d2cfgr:08X} PLLCKSELR=0x{pllcksel:08X} PLL1DIVR=0x{pll1divr:08X}")
print(f"real clocks: SYSCLK source {['HSI','CSI','HSE','PLL1'][sws]} {sysclk/1e6:.1f} MHz, CM7 core {core/1e6:.1f} MHz, HCLK (D2) {hclk/1e6:.1f} MHz, PCLK1 {pclk1/1e6:.1f} MHz, TIM5 clock {tim/1e6:.1f} MHz")
print(f"CM7 variables: SystemCoreClock {scc/1e6:.1f} MHz, SystemD2Clock {d2c/1e6:.1f} MHz")
print(f"TIM5: PSC={psc} ARR={arr} -> counter {cnt/1e6:.4f} MHz, tick {(arr+1)/cnt*1e3:.4f} ms (rate {cnt/1e6*1000/(arr+1):.4f})")
ok = scc == core and d2c == hclk and abs(cnt - 1e6) < 1 and arr == 999
print(f"T2 -> {'PASS' if ok else 'FAIL'} (CM7 variables = real clocks, TIM5 counter 1 MHz)")
EOF
