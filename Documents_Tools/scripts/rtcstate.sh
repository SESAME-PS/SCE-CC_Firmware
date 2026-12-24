#!/bin/bash
# rtcstate.sh : read and decode the RTC, the backup domain and the VBAT state over SWD
# (ST-LINK, AP0, hot plug, no halt). First used by test T0 of the spec rtc_enable.
# Reads RCC_BDCR, RCC_CSR, RCC_RSR, the APB4 clock enables, PWR_CR1/CR2/CR3 and
# the RTC registers TR, DR, CR, ISR, PRER, BKP0R. The RTC registers read 0 when
# its APB clock (RTCAPBEN) is off: the script shows this.
CLI=${STM32_PROG:-$(ls /opt/stm32cubeprog/bin/STM32_Programmer_CLI /opt/st/stm32cubeide_*/plugins/*cubeprogrammer.linux64*/tools/bin/STM32_Programmer_CLI 2>/dev/null | head -1)}
# rd ADDR N : print N words from ADDR, one hex value on each line
rd() {
  timeout 60 "$CLI" -c port=SWD mode=HOTPLUG ap=0 -r32 "$1" $(($2 * 4)) 2>&1 | sed 's/\x1b\[[0-9;]*m//g' \
    | grep "^0x" | awk '{for (i = 3; i <= NF; i++) print $i}'
}
echo "# rtcstate.sh $(date -Iseconds)"
v=()
for blk in "0x58024470 2" "0x580244D0 1" "0x580244F4 1" "0x58024554 1" "0x580245B4 1" \
           "0x58024800 4" "0x58004000 5" "0x58004050 1"; do
  out=$(rd $blk)
  n=${blk#* }
  [ "$(echo "$out" | grep -c .)" -lt "$n" ] && { echo "read error at ${blk% *}"; exit 1; }
  v+=($(echo "$out" | head -n "$n"))
done
python3 - "${v[@]}" <<'EOF'
import sys
(bdcr, csr, rsr, apb4, c1apb4, c2apb4, cr1, csr1, cr2, cr3,
 tr, dr, rcr, isr, prer, bkp0) = [int(x, 16) for x in sys.argv[1:]]
b = lambda r, n: (r >> n) & 1
print(f"RCC_BDCR=0x{bdcr:08X} RCC_CSR=0x{csr:08X} RCC_RSR=0x{rsr:08X}")
print(f"  LSEON={b(bdcr,0)} LSERDY={b(bdcr,1)} LSEBYP={b(bdcr,2)} LSEDRV={(bdcr>>3)&3} "
      f"LSECSSON={b(bdcr,5)} LSECSSD={b(bdcr,6)} RTCSEL={(bdcr>>8)&3} "
      f"({['none','LSE','LSI','HSE/RTCPRE'][(bdcr>>8)&3]}) RTCEN={b(bdcr,15)} BDRST={b(bdcr,16)}")
print(f"  LSION={b(csr,0)} LSIRDY={b(csr,1)}")
flags = [(17,'RMVF'),(19,'C1RST'),(20,'C2RST'),(21,'BORRST'),(22,'PINRST'),(23,'PORRST'),
         (24,'SFT1RST'),(25,'SFT2RST'),(26,'IWDG1RST'),(28,'WWDG1RST'),(30,'LPWR1RST')]
print(f"  RSR flags: {' '.join(n for i, n in flags if b(rsr, i)) or 'none'}")
print(f"RTCAPBEN: APB4ENR={b(apb4,16)} C1_APB4ENR={b(c1apb4,16)} C2_APB4ENR={b(c2apb4,16)}")
print(f"PWR_CR1=0x{cr1:08X} CSR1=0x{csr1:08X} CR2=0x{cr2:08X} CR3=0x{cr3:08X}")
print(f"  DBP={b(cr1,8)}  BREN={b(cr2,0)} MONEN={b(cr2,4)} BRRDY={b(cr2,16)} "
      f"VBATL={b(cr2,20)} VBATH={b(cr2,21)} TEMPL={b(cr2,22)} TEMPH={b(cr2,23)}")
print(f"  VBE={b(cr3,8)} VBRS={b(cr3,9)} (VBAT charge) USB33DEN={b(cr3,24)} USB33RDY={b(cr3,26)}")
bcd = lambda x: (x >> 4) * 10 + (x & 0xF)
print(f"RTC TR=0x{tr:08X} DR=0x{dr:08X} CR=0x{rcr:08X} ISR=0x{isr:08X} PRER=0x{prer:08X} BKP0R=0x{bkp0:08X}")
if not (b(c1apb4,16) or b(c2apb4,16) or b(apb4,16)):
    print("  RTC APB clock off: the RTC register values are not valid")
else:
    print(f"  time 20{bcd(dr>>16&0xFF):02d}-{bcd(dr>>8&0x1F):02d}-{bcd(dr&0x3F):02d} "
          f"{bcd(tr>>16&0x3F):02d}:{bcd(tr>>8&0x7F):02d}:{bcd(tr&0x7F):02d}  "
          f"INITS={b(isr,4)} RSF={b(isr,5)} INITF={b(isr,6)} INIT={b(isr,7)}  "
          f"PREDIV_A={(prer>>16)&0x7F} PREDIV_S={prer&0x7FFF}")
EOF
