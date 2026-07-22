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
_Min_Stack_Size = 0x400; /* required amount of stack */

/* Specify the memory areas */
MEMORY
{
  FLASH     (rx)  : ORIGIN = 0x08100000, LENGTH = 1024K - 256K  /* Memory is divided. Actual start is 0x08000000 and actual length is 2048K */
  CM7_FLASH (rx)  : ORIGIN = 0x081C0000, LENGTH = 128K          /* The second to last 128Kbytes are used to store CM7 program */
  USR_FLASH (rx)  : ORIGIN = 0x080E0000, LENGTH = 128K          /* The last 128k of flash bank1 is used to store system data */
  RAM       (xrw) : ORIGIN = 0x24008000, LENGTH = 480K          /* Memory is divided. Actual start is 0x24000000 and actual length is 512K (AXI RAM) */ 
  RAM_S3    (xrw) : ORIGIN = 0x30040000, LENGTH = 32K           /* This includes SRAM3 */
  RAM_ADC   (xrw) : ORIGIN = 0x30000000, LENGTH = 256K          /* This includes SRAM1 and SRAM2 (shared between cores) */
  SDRAM     (rw)  : ORIGIN = 0xC0000000, LENGTH = 8M            /* External SRAM attached to the controller on the PORTENTA H7 (shared between cores) */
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

  /* User data section at the end of the flash to store parameters data etc. */
  .usr_flash (NOLOAD):
  {
    . = ALIGN(4);
    _user_flash_start = .; /* create a global symbol at user_data start */
    KEEP(*(.usr_flash))
    . = ALIGN(4);
    _user_flash_end = .;  /* create a global symbol at user_data end */
  } >USR_FLASH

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

  .ethernet_data :
  {
	PROVIDE_HIDDEN (__ethernet_data_start = .);
	KEEP (*(SORT(.ethernet_data.*)))
	KEEP (*(.ethernet_data*))
	PROVIDE_HIDDEN (__ethernet_data_end = .);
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
     Placed right after .adc_data in the shared RAM_ADC region so it lands at the
     same physical address for both cores. */
  .shared_data (NOLOAD):
  {
    . = ALIGN(32);
    PROVIDE_HIDDEN (__shared_data_start = .);
    KEEP (*(SORT(.shared_data.*)))
    KEEP (*(.shared_data*))
    . = ALIGN(32);
    PROVIDE_HIDDEN (__shared_data_end = .);
  } >RAM_ADC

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


