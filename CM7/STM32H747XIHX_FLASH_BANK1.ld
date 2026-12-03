/*
******************************************************************************
**
**  File        : LinkerScript.ld
**
**  Author      : STM32CubeIDE
**
**  Abstract    : Linker script for STM32H7 series
**                  FLASH     = 768K  Memory is divided. Actual start is 0x08000000 and actual length is 2048K
**                  CM4_FLASH = 128K  The second to last 128Kbytes are used to stor CM4 program 
**                  USR_FLASH = 128K  The last 128k of the first 1024kB of flash is used to store user data
**                  RAM       = 512K  Memory is divided. Actual start is 0x24000000 and actual length is 512K (AXI RAM)
**                  RAM_ADC   = 256K  This includes SRAM1 and SRAM2 
**                  /* RAM_D3 TH = 64K  This is SRAM4 - Used by CM4
**                  DTCMRAM   = 128K
**                  ITCMRAM   = 64K
**
**                Set heap size, stack size and stack location according
**                to application requirements.
**
**                Set memory bank area and size if external memory is used.
**
**  Target      : STMicroelectronics STM32
**
**  Distribution: The file is distributed as is without any warranty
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
*****************************************************************************
*/

/* Entry Point */
ENTRY(Reset_Handler)

/* Highest address of the user mode stack */
_estack = ORIGIN(DTCMRAM) + LENGTH(DTCMRAM); /* end of "RAM" Ram type memory, This is not really used, check DTCM block below */

_Min_Heap_Size = 0x200; /* required amount of heap  */
_Min_Stack_Size = 0x400; /* required amount of stack */

/* Memories definition */
MEMORY
{
  FLASH       (rx)  : ORIGIN = 0x081C0000, LENGTH = 128K  /* Memory is divided. Actual start is 0x08000000 and actual length is 2048K */
  USR_FLASH   (rx)  : ORIGIN = 0x080E0000, LENGTH = 128K  /* The last 128k of the first 1024kB of flash is used to store user data */
  RAM         (xrw) : ORIGIN = 0x24000000, LENGTH = 32K  /* Memory is divided. Actual start is 0x24000000 and actual length is 512K (AXI RAM) */
  RAM_ADC     (xrw) : ORIGIN = 0x10000000, LENGTH = 256K  /* This includes SRAM1 and SRAM2 (shared between cores) */
  /* RAM_D3    (xrw) : ORIGIN = 0x38000000, LENGTH = 64K   /* This is SRAM4 - Used by CM4*/
  DTCMRAM     (xrw) : ORIGIN = 0x20000000, LENGTH = 128K
  AXI_SHARED  (rw)  : ORIGIN = 0x2407B000, LENGTH = 20K   /* SHARED registers (4K) + ADC store (16K), shared with CM4 (shared_data.h, adc_store.h) */
  ITCMRAM_ISR (xrw) : ORIGIN = 0x00000000, LENGTH = 1K    /* This is used for the interrupt vector table, to be copied by user*/
  ITCMRAM     (xrw) : ORIGIN = 0x00000000 + 1K, LENGTH = 64K - 1K /* all the ramaining code goes here */
  SDRAM       (rw)  : ORIGIN = 0xC0100000, LENGTH = 1M     /* External SDRAM for CM7; CM4 has 0xC0000000 (1M), the ADC ring 0xC0200000 (6M), see adc_store.h */
}

/* Sections */
SECTIONS
{
  /* The startup code into "FLASH" Rom type memory */
  _siisr_vector = LOADADDR(.isr_vector);
  .isr_vector :
  {
    . = ALIGN(4);
    _sisr_vector = .;    /* create a global symbol at data start */
    KEEP(*(.isr_vector)) /* Startup code */
    . = ALIGN(4);
    _eisr_vector = .;    /* define a global symbol at data end */
  } >FLASH

  /* User data section at the end of the flash to store parameters data etc. */
  .usr_flash (NOLOAD):
  {
    . = ALIGN(4);
    _user_flash_start = .; /* create a global symbol at user_data start */
    KEEP(*(.usr_flash))
    . = ALIGN(4);
    _user_flash_end = .;  /* create a global symbol at user_data end */
  } >USR_FLASH

  /* Reset_Hanlder, ExitRun0Mode and SystemInit go into flash to be able to start when ITCM is empty */
  .startup_code :
  {
    . = ALIGN(4);
    *(.text.Reset_Handler)
    *(.text.SystemInit)
    *(.text.ExitRun0Mode)
    . = ALIGN(4);
  } >FLASH

  /* use the 64K ITCM RAM for fast code execution of all remaining code */
  /* used by the startup to initialize data */
  _siitcm = LOADADDR(ITCM);
  ITCM : 
  {
    . = ALIGN(4);
    _sitcm = .;        		/* create a global symbol at data start */
    *(.itcmram)           /* define a location for funcitons to be placed in ITCMRAM */
    *(.itcmram*)

    *(.text)           /* .text sections (code) */
    *(.text*)          /* .text* sections (code) */
    *(.glue_7)         /* glue arm to thumb code */
    *(.glue_7t)        /* glue thumb to arm code */
    *(.eh_frame)

    KEEP (*(.init))
    KEEP (*(.fini))

    . = ALIGN(4);
    _eitcm = .;        		/* define a global symbol at data end */
  } >ITCMRAM AT> FLASH

  /* The program code and other data into "FLASH" Rom type memory */
  .text :
  {
    . = ALIGN(4);
    /* *(.text)           /* .text sections (code) */
    /* *(.text*)          /* .text* sections (code) */
    /* *(.glue_7)         /* glue arm to thumb code */
    /* *(.glue_7t)        /* glue thumb to arm code */
    /* *(.eh_frame)

    /* KEEP (*(.init)) */
    /* KEEP (*(.fini)) */

    . = ALIGN(4);
    _etext = .;        /* define a global symbols at end of code */
  } >FLASH

  /* Constant data into "DTCM" Memory from FLASH type memory */
  _sidtcm_rodata = LOADADDR(.dtcm_rodata);
  .dtcm_rodata :
  {
    . = ALIGN(4);
    _sdtcm_rodata = .;
    *(.rodata)         /* .rodata sections (constants, strings, etc.) */
    *(.rodata*)        /* .rodata* sections (constants, strings, etc.) */
    . = ALIGN(4);
    _edtcm_rodata = .;
  } >DTCMRAM AT> FLASH

  .ARM.extab (READONLY) : /* The READONLY keyword is only supported in GCC11 and later, remove it if using GCC10 or earlier. */
  {
    . = ALIGN(4);
    *(.ARM.extab* .gnu.linkonce.armextab.*)
    . = ALIGN(4);
  } >FLASH
  .ARM (READONLY) : /* The READONLY keyword is only supported in GCC11 and later, remove it if using GCC10 or earlier. */
  {
    . = ALIGN(4);
    __exidx_start = .;
    *(.ARM.exidx*)
    __exidx_end = .;
    . = ALIGN(4);
  } >FLASH

  .preinit_array (READONLY) : /* The READONLY keyword is only supported in GCC11 and later, remove it if using GCC10 or earlier. */
  {
    . = ALIGN(4);
    PROVIDE_HIDDEN (__preinit_array_start = .);
    KEEP (*(.preinit_array*))
    PROVIDE_HIDDEN (__preinit_array_end = .);
    . = ALIGN(4);
  } >FLASH

  .init_array (READONLY) : /* The READONLY keyword is only supported in GCC11 and later, remove it if using GCC10 or earlier. */
  {
    . = ALIGN(4);
    PROVIDE_HIDDEN (__init_array_start = .);
    KEEP (*(SORT(.init_array.*)))
    KEEP (*(.init_array*))
    PROVIDE_HIDDEN (__init_array_end = .);
    . = ALIGN(4);
  } >FLASH

  .fini_array (READONLY) : /* The READONLY keyword is only supported in GCC11 and later, remove it if using GCC10 or earlier. */
  {
    . = ALIGN(4);
    PROVIDE_HIDDEN (__fini_array_start = .);
    KEEP (*(SORT(.fini_array.*)))
    KEEP (*(.fini_array*))
    PROVIDE_HIDDEN (__fini_array_end = .);
    . = ALIGN(4);
  } >FLASH

  /* Used by the startup to initialize data */
  _sidata = LOADADDR(.data);

  /* Initialized data sections into "RAM" Ram type memory */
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
  } >DTCMRAM AT> FLASH

  .ram_data (NOLOAD):
  {
    . = ALIGN(32);    /* Add 32-byte alignment requirement */
    PROVIDE_HIDDEN (__ram_data_start = .);
    KEEP (*(SORT(.ram_data.*)))
    KEEP (*(.ram_data*))
    . = ALIGN(32);    /* Ensure section end is also aligned */
    PROVIDE_HIDDEN (__ram_data_end = .);
  } >RAM
  
  .adc_data (NOLOAD):
  {
    . = ALIGN(32);    /* Add 32-byte alignment requirement */
    PROVIDE_HIDDEN (__adc_data_start = .);
    KEEP (*(SORT(.adc_data.*)))
    KEEP (*(.adc_data*))
    . = ALIGN(32);    /* Ensure section end is also aligned */
    PROVIDE_HIDDEN (__adc_data_end = .);
  } >RAM_ADC

  /* Cross-core shared 32-bit register block (see Common/header/shared_data.h).
     Fixed address at the start of AXI_SHARED, the same for both cores
     (SHARED_DATA_BASE); the ADC store follows at 0x2407C000. */
  .shared_data 0x2407B000 (NOLOAD):
  {
    . = ALIGN(32);
    PROVIDE_HIDDEN (__shared_data_start = .);
    KEEP (*(SORT(.shared_data.*)))
    KEEP (*(.shared_data*))
    . = ALIGN(32);
    PROVIDE_HIDDEN (__shared_data_end = .);
  } >AXI_SHARED

  /* Uninitialized data section into "RAM" Ram type memory */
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
  } >DTCMRAM

  /* User_heap_stack section, used to check that there is enough "RAM" Ram  type memory left */
  ._user_heap_stack :
  {
    . = ALIGN(8);
    PROVIDE ( end = . );
    PROVIDE ( _end = . );
    . = . + _Min_Heap_Size;
    . = . + _Min_Stack_Size;
    _estack = .;
    . = ALIGN(8);
  } >DTCMRAM

  ._dtcram :
  {
    . = ALIGN(8);
    *(.dtcmram)
    PROVIDE (  end = . );
    PROVIDE ( _end = . );
  } >DTCMRAM

    /* External SDRAM */
  .sdram (NOLOAD):
  {
    PROVIDE_HIDDEN (__sdram_start = .);
    KEEP (*(SORT(.sdram.*)))
    KEEP (*(.sdram*))
    PROVIDE_HIDDEN (__sdram_end = .);
  } >SDRAM

  /* ADC store: ping-pong and control area shared by both cores, at the same
   * address in both linker scripts (Common/header/adc_store.h). */
  .adc_store 0x2407C000 (NOLOAD):
  {
    KEEP (*(.adc_store))
  } >AXI_SHARED

  /* Remove information from the compiler libraries */
  /DISCARD/ :
  {
    libc.a ( * )
    libm.a ( * )
    libgcc.a ( * )
  }

  .ARM.attributes 0 : { *(.ARM.attributes) }
}

/* ADC store layout (Common/header/adc_store.h): the shared AXI block sits where
 * both cores expect it, and the general SDRAM area stays clear of the ADC ring
 * at 0xC0200000. */
ASSERT(ADDR(.adc_store) == 0x2407C000, ".adc_store must be at ADC_STORE_AXI_BASE")
ASSERT(ADDR(.shared_data) == 0x2407B000, ".shared_data must be at SHARED_DATA_BASE")
ASSERT(ADDR(.shared_data) + SIZEOF(.shared_data) <= ADDR(.adc_store), ".shared_data overlaps the ADC store")
ASSERT(ORIGIN(RAM) + LENGTH(RAM) <= ORIGIN(AXI_SHARED), "RAM overlaps the shared AXI block")
ASSERT(ORIGIN(SDRAM) + LENGTH(SDRAM) <= 0xC0200000, "general SDRAM overlaps the ADC ring")
