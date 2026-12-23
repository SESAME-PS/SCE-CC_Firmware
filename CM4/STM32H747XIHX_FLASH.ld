/*
******************************************************************************
**
**  File        : LinkerScript.ld
**
**  Author      : STM32CubeIDE
**
**  Abstract    : Linker script for STM32H7 series
**                1024Kbytes FLASH and 32Kbytes RAM
**                256Kbytes for shared ADC Data
**
**                Set heap size, stack size and stack location according
**                to application requirements.
**
**                Set memory bank area and size if external memory is used.
**
**  Target      : STMicroelectronics STM32
**
**  Distribution: The file is distributed as is, without any warranty
**                of any kind.
**
*****************************************************************************
** @attention
**
** Copyright (c) 2025 STMicroelectronics.
** All rights reserved.
**
** This software is licensed under terms that can be found in the LICENSE file
** in the root directory of this software component.
** If no LICENSE file comes with this software, it is provided AS-IS.
**
****************************************************************************
*/

/* Entry Point */
ENTRY(Reset_Handler)

/* Highest address of the user mode stack */
_estack = ORIGIN(RAM) + LENGTH(RAM);    /* end of RAM */
/* Generate a link error if heap and stack don't fit into RAM */
_Min_Heap_Size = 0x200;      /* required amount of heap  */
_Min_Stack_Size = 0x600; /* main stack (MSP): 880 B (CM4) / 812 B (CM7) used at the worst case; 1.5 KB, user decision (spec task_stack_sizing, TS5) */

/* Specify the memory areas */
MEMORY
{
  FLASH     (rx)  : ORIGIN = 0x08100000, LENGTH = 1024K - 256K  /* Memory is divided. Actual start is 0x08000000 and actual length is 2048K */
  CM7_FLASH (rx)  : ORIGIN = 0x081C0000, LENGTH = 128K          /* The second to last 128Kbytes are used to store CM7 program */
  RAM       (xrw) : ORIGIN = 0x30000000, LENGTH = 288K          /* D2 SRAM1+2+3 (contiguous), CM4 only: local to CM4, DMA1, SDMMC2 and the Ethernet DMA */
  AXI_SHARED  (rw)  : ORIGIN = 0x2405F000, LENGTH = 132K  /* SHARED registers (4K) + ADC store (128K, live ring of 8 blocks), shared with CM7 (shared_data.h, adc_store.h) */
  /* AXI SRAM 0x24000000-0x2405EFFF is not used by CM4: CM7 RAM (4K) and AXI_FREE (376K), see the CM7 script. */
  SDRAM     (rw)  : ORIGIN = 0xC0000000, LENGTH = 512K          /* External SDRAM for CM4; the ADC store ring follows at 0xC0080000 (7.5M), see adc_store.h */
  RAM_D3      (rw)  : ORIGIN = 0x38000000, LENGTH = 64K    /* SRAM4 (D3): crash record of both cores at the start (crash_record.h); the rest is not used */
}

/* Define output sections */
SECTIONS
{
  /* The startup code goes first into FLASH */
  .isr_vector :
  {
    . = ALIGN(4);
    KEEP(*(.isr_vector)) /* Startup code */
    . = ALIGN(4);
  } >FLASH

  /* The program code and other data goes into FLASH */
  .text :
  {
    . = ALIGN(4);
    *(.text)           /* .text sections (code) */
    *(.text*)          /* .text* sections (code) */
    *(.glue_7)         /* glue arm to thumb code */
    *(.glue_7t)        /* glue thumb to arm code */
    *(.eh_frame)

    KEEP (*(.init))
    KEEP (*(.fini))

    . = ALIGN(4);
    _etext = .;        /* define a global symbols at end of code */
  } >FLASH

  /* Constant data goes into FLASH */
  .rodata :
  {
    . = ALIGN(4);
    *(.rodata)         /* .rodata sections (constants, strings, etc.) */
    *(.rodata*)        /* .rodata* sections (constants, strings, etc.) */
    . = ALIGN(4);
  } >FLASH

  .ARM.extab (READONLY) : /* The READONLY keyword is only supported in GCC11 and later, remove it if using GCC10 or earlier. */
  {
    *(.ARM.extab* .gnu.linkonce.armextab.*)
  } >FLASH
  .ARM (READONLY) : /* The READONLY keyword is only supported in GCC11 and later, remove it if using GCC10 or earlier. */
  {
    __exidx_start = .;
    *(.ARM.exidx*)
    __exidx_end = .;
  } >FLASH

  .preinit_array (READONLY) : /* The READONLY keyword is only supported in GCC11 and later, remove it if using GCC10 or earlier. */
  {
    PROVIDE_HIDDEN (__preinit_array_start = .);
    KEEP (*(.preinit_array*))
    PROVIDE_HIDDEN (__preinit_array_end = .);
  } >FLASH
  .init_array (READONLY) : /* The READONLY keyword is only supported in GCC11 and later, remove it if using GCC10 or earlier. */
  {
    PROVIDE_HIDDEN (__init_array_start = .);
    KEEP (*(SORT(.init_array.*)))
    KEEP (*(.init_array*))
    PROVIDE_HIDDEN (__init_array_end = .);
  } >FLASH
  .fini_array (READONLY) : /* The READONLY keyword is only supported in GCC11 and later, remove it if using GCC10 or earlier. */
  {
    PROVIDE_HIDDEN (__fini_array_start = .);
    KEEP (*(SORT(.fini_array.*)))
    KEEP (*(.fini_array*))
    PROVIDE_HIDDEN (__fini_array_end = .);
  } >FLASH

  /* used by the startup to initialize data */
  _sidata = LOADADDR(.data);

  /* Initialized data sections goes into RAM, load LMA copy after code */
  .data :
  {
    . = ALIGN(4);
    _sdata = .;        /* create a global symbol at data start */
    *(.data)           /* .data sections */
    *(.data*)          /* .data* sections */
    *(.RamFunc)        /* .RamFunc sections */
    *(.RamFunc*)       /* .RamFunc* sections */

    . = ALIGN(4);
    _edata = .;        /* define a global symbol at data end */
  } >RAM AT> FLASH

  /* Ethernet DMA descriptors (NetworkInterface.c). NOLOAD: the driver clears
     them in xSTM32H_NetworkInterfaceInitialise(), so they need no flash copy.
     The packet buffers come from the FreeRTOS heap (BufferAllocation_2); the
     driver's static pool is off (niSTATIC_PACKET_POOL, FreeRTOSIPConfig.h). */
  .ethernet_data (NOLOAD) :
  {
	PROVIDE_HIDDEN (__ethernet_data_start = .);
	KEEP (*(SORT(.ethernet_data.*)))
	KEEP (*(.ethernet_data*))
	PROVIDE_HIDDEN (__ethernet_data_end = .);
  } >RAM

  /* Cross-core shared 32-bit register block (see Common/header/shared_data.h).
     Fixed address at the start of AXI_SHARED, the same for both cores
     (SHARED_DATA_BASE); the ADC store follows at 0x24060000. */
  .shared_data 0x2405F000 (NOLOAD):
  {
    . = ALIGN(32);
    PROVIDE_HIDDEN (__shared_data_start = .);
    KEEP (*(SORT(.shared_data.*)))
    KEEP (*(.shared_data*))
    . = ALIGN(32);
    PROVIDE_HIDDEN (__shared_data_end = .);
  } >AXI_SHARED

  /* Crash record of both cores (Common/header/crash_record.h, spec failure_hooks):
     the record slots and the fault stacks in SRAM4. NOLOAD and outside .data
     and .bss: the startup code does not clear it, so it stays after a reset.
     Fixed address, the same for both cores (CRASH_SRAM_BASE). */
  .crash_record 0x38000000 (NOLOAD):
  {
    KEEP (*(.crash_record))
  } >RAM_D3
  ASSERT(ADDR(.crash_record) == 0x38000000, "the crash record must be at CRASH_SRAM_BASE (crash_record.h)")
  ASSERT(SIZEOF(.crash_record) == 0x500, "the crash record must be CRASH_SRAM_SIZE bytes (crash_record.h)")

  /* Uninitialized data section */
  . = ALIGN(4);
  .bss :
  {
    /* This is used by the startup in order to initialize the .bss section */
    _sbss = .;         /* define a global symbol at bss start */
    __bss_start__ = _sbss;
    *(.bss)
    *(.bss*)
    *(COMMON)

    . = ALIGN(4);
    _ebss = .;         /* define a global symbol at bss end */
    __bss_end__ = _ebss;
  } >RAM

  /* User_heap_stack section, used to check that there is enough RAM left */
  ._user_heap_stack :
  {
    . = ALIGN(8);
    PROVIDE ( end = . );
    PROVIDE ( _end = . );
    . = . + _Min_Heap_Size;
    . = . + _Min_Stack_Size;
    . = ALIGN(8);
  } >RAM

    /* External SDRAM */
  .sdram (NOLOAD):
  {
    PROVIDE_HIDDEN (__sdram_start = .);
    KEEP (*(SORT(.sdram.*)))
    KEEP (*(.sdram*))
    PROVIDE_HIDDEN (__sdram_end = .);
  } >SDRAM

  /* ADC store: live ring and control area shared by both cores, at the same
   * address in both linker scripts (Common/header/adc_store.h). */
  .adc_store 0x24060000 (NOLOAD):
  {
    KEEP (*(.adc_store))
  } >AXI_SHARED

  .cm7_code :
  {
  cm7_code_start = .;
  KEEP(*(.cm7_code));
  cm7_code_end = .;
  } > CM7_FLASH

  /* Remove information from the standard libraries */
  /DISCARD/ :
  {
    libc.a ( * )
    libm.a ( * )
    libgcc.a ( * )
  }

  .ARM.attributes 0 : { *(.ARM.attributes) }
}

/* Parameters are stored in the external QSPI flash (flash_store.c), not here. */
ASSERT(ORIGIN(FLASH) + LENGTH(FLASH) <= ORIGIN(CM7_FLASH), "CM4 image overlaps the CM7 image")

/* ADC store layout (Common/header/adc_store.h): the shared AXI block sits where
 * both cores expect it, and the general SDRAM area stays clear of the ADC ring
 * at 0xC0080000. */
ASSERT(ADDR(.adc_store) == 0x24060000, ".adc_store must be at ADC_STORE_AXI_BASE")
ASSERT(ADDR(.shared_data) == 0x2405F000, ".shared_data must be at SHARED_DATA_BASE")
ASSERT(ADDR(.shared_data) + SIZEOF(.shared_data) <= ADDR(.adc_store), ".shared_data overlaps the ADC store")
ASSERT(ORIGIN(RAM) == 0x30000000 && LENGTH(RAM) <= 288K, "CM4 RAM must stay inside D2 SRAM1-3 (0x30000000-0x30047FFF)")
ASSERT(ORIGIN(SDRAM) + LENGTH(SDRAM) <= 0xC0080000, "general SDRAM overlaps the ADC ring")
