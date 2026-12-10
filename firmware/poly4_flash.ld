/*
Poly-4 linker script for STM32F405RG (Clouds): application at 0x08008000
after the stock audio bootloader (sector 0) and settings (sector 1).
Derived from stmlib stm32f4xx_flash_application_large.ld (MIT).
*/

ENTRY(Reset_Handler)

_estack = 0x20020000;

_Min_Heap_Size = 0;
_Min_Stack_Size = 0x1000;  /* 4 KB reserved for the stack */


MEMORY
{
  RAM (xrw)        : ORIGIN = 0x20000000, LENGTH = 128K
  CCMRAM (xrw)     : ORIGIN = 0x10000000, LENGTH = 64K
  FLASH (rx)       : ORIGIN = 0x08008000, LENGTH = 480K  /* sectors 2-7 only */
}

SECTIONS
{
  /* Sector 2 (0x08008000, 16 KB): the fixed boot stub (poly4/boot_stub.cc)
     and the user configuration block at 0x08008200, nothing else. It is
     identical in every build except for the configuration, so the
     configurator can re-flash this sector alone ("quick flash"). */
  .boot_stub :
  {
    KEEP(*(.boot_stub))
  } >FLASH
  ASSERT(SIZEOF(.boot_stub) <= 0x200, "boot stub overlaps the config block")

  .poly4_config 0x08008200 :
  {
    KEEP(*(.poly4_config))
    . = ALIGN(16);
  } >FLASH

  /* Sector 3 (0x0800C000) onwards: the firmware, real vector table first. */
  .isr_vector 0x0800C000 :
  {
    KEEP(*(.isr_vector))            /* Startup code */
    . = ALIGN(16);
  } >FLASH

  .flashtext :
  {
    . = ALIGN(16);
    *(.flashtext)            /* Startup code */
    . = ALIGN(16);
  } >FLASH

  .text :
  {
    . = ALIGN(16);
    *(.text)                   /* remaining code */
    *(.text.*)                 /* remaining code */
    *(.rodata)                 /* read-only data (constants) */
    *(.rodata*)
    *(.glue_7)
    *(.glue_7t)
    KEEP (*(.init))
    KEEP (*(.fini))
    . = ALIGN(16);
     _etext = .;
     
  } >FLASH
  
  .ARM.extab : { *(.ARM.extab* .gnu.linkonce.armextab.*) } >FLASH
  .ARM.exidx :
  {
    __exidx_start = .;
    *(.ARM.exidx* .gnu.linkonce.armexidx.*)
    __exidx_end = .;
  } >FLASH

  _sidata = LOADADDR(.data);
  .data :
  {
    . = ALIGN(16);
    _sdata = . ;
    *(.ramtext*)
    . = ALIGN(16);
    *(.data*)
    *(.data.*)
    . = ALIGN(16);
     _edata = . ;
  } >RAM AT> FLASH

  .bss :
  {
    . = ALIGN(16);
    _sbss = .;
    *(.bss)
    *(.bss*)
    *(COMMON)
    . = ALIGN(16);
   _ebss = . ;
  } >RAM
  
  PROVIDE ( end = _ebss );
  PROVIDE ( _end = _ebss );
  
  ._user_heap_stack :
  {
    . = ALIGN(16);
    PROVIDE ( end = . );
    PROVIDE ( _end = . );
    . = . + _Min_Heap_Size;
    . = . + _Min_Stack_Size;
    . = ALIGN(16);
  } >RAM
  
  /* CCM section, vars must be located here explicitly */
  /* Example: int foo __attribute__ ((section (".ccmdata"))); */
  .ccmdata (NOLOAD) :
  {
    . = ALIGN(16);
    *(.ccmdata)
    . = ALIGN(16);
  } >CCMRAM
 
  DISCARD :
  {
    libc.a ( * )
    libm.a ( * )
    libgcc.a ( * )
  }
}
