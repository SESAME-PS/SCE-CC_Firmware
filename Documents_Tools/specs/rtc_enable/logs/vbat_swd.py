#!/usr/bin/env python3
# F2 test: measure VBAT (ADC3 channel 17 = VBAT/4) and VREFINT (channel 19) over SWD, ADC3 driven from the host.
import subprocess, re, time
CLI = "/opt/stm32cubeprog/bin/STM32_Programmer_CLI"

def rd(addr, ap=0, size=4):
    out = subprocess.run([CLI, "-c", "port=SWD", "mode=HOTPLUG", "ap=%d" % ap, "-r32", hex(addr), str(size)],
                         capture_output=True, text=True).stdout
    out = re.sub(r"\x1b\[[0-9;]*m", "", out)
    m = re.search(r"^0x[0-9A-Fa-f]+ : ([0-9A-Fa-f]+)", out, re.M)
    return int(m.group(1), 16) if m else None

def wr(addr, val):
    subprocess.run([CLI, "-c", "port=SWD", "mode=HOTPLUG", "ap=0", "-w32", hex(addr), "0x%08X" % val],
                   capture_output=True, text=True)

AHB4ENR, D3CCIPR = 0x580244E0, 0x58024458
ADC3, CCR = 0x58026000, 0x58026308
ISR, CR, SMPR2, PCSEL, SQR1, DR = ADC3 + 0x00, ADC3 + 0x08, ADC3 + 0x18, ADC3 + 0x1C, ADC3 + 0x30, ADC3 + 0x40

print("# F2: VBAT over SWD (ADC3 ch17 = VBAT/4, ch19 = VREFINT), 16 bit, per_ck (HSI 64 MHz) / 32")
ahb4, d3 = rd(AHB4ENR), rd(D3CCIPR)
wr(AHB4ENR, ahb4 | (1 << 24))
wr(D3CCIPR, (d3 & ~(3 << 16)) | (2 << 16))
wr(CCR, (0x8 << 18) | (1 << 24) | (1 << 22))
wr(CR, 0x10000000)                       # DEEPPWD 0, ADVREGEN 1
time.sleep(0.1)
wr(SMPR2, (7 << 21) | (7 << 27))         # 810.5 cycles on ch17 and ch19
wr(CR, 0x10000001)                       # ADEN
time.sleep(0.1)
print("ADC3 CR 0x%08X ISR 0x%08X CCR 0x%08X" % (rd(CR), rd(ISR), rd(CCR)))
res = {}
for ch in (17, 19, 17, 19):
    wr(PCSEL, 1 << ch)
    wr(SQR1, ch << 6)
    wr(CR, 0x10000005)                   # ADSTART
    time.sleep(0.1)
    isr, dr = rd(ISR), rd(DR)
    res.setdefault(ch, []).append(dr)
    print("ch%d: ISR 0x%08X DR %d" % (ch, isr, dr))
cal = rd(0x1FF1E860) & 0xFFFF
wr(CR, 0x10000003)                       # ADDIS
wr(CCR, 0)
wr(D3CCIPR, d3)
vb = sum(res[17]) / len(res[17]); vr = sum(res[19]) / len(res[19])
vdda = 3.3 * cal / vr if vr else 0
print("VREFINT_CAL %d -> VDDA %.3f V; VBAT/4 raw %.0f -> VBAT %.3f V" % (cal, vdda, vb, 4 * vb / 65535 * vdda))
