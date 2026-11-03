/* P3 phase overlay: business UART TX storage, Flash SPI code and pairing
 * control code share one 1 KiB VMA. Only one phase owns it at a time.
 * Startup clears it as part of BSS; explicit prepare() calls load code.
 * The storage is NOLOAD, so its zero bytes do not consume the Flash image.
 */
ENTRY( _start )

MEMORY
{
 
	FLASH (rx) : ORIGIN = 0x00000000, LENGTH = 232K
	RAM (xrw) : ORIGIN = 0x20000000, LENGTH = 12K 
}

SECTIONS
{
	.init :
	{
		_sinit = .;
		. = ALIGN(4);
		KEEP(*(SORT_NONE(.init)))
		. = ALIGN(4);
		_einit = .;
	} >FLASH AT>FLASH
	
    .highcode_initlalign :  
    {       
        . = ALIGN(4);
        PROVIDE(_highcode_init_lma = .); 
    } >FLASH AT>FLASH 
    
    .highcodelalign :  
    {       
        . = ALIGN(4);
        PROVIDE(_highcode_lma = .); 
    } >FLASH AT>FLASH 
    
    .highcode : 
    {
        . = ALIGN(4);
        PROVIDE(_highcode_vma_start = .);
        . = ALIGN(1024);
        KEEP(*(.vector));
        *(.highcode);
        *(.highcode.*);
		. = ALIGN(4); 
        PROVIDE(_highcode_vma_end = .);
    } >RAM AT>FLASH
     
	.text :
	{
		. = ALIGN(4);
		KEEP(*(SORT_NONE(.handle_reset)))
		*(.vector_handler)
		*(.text)
		*(.text.*)
		*(.rodata)
		*(.rodata*)
  *(.sdata2.*)
		*(.glue_7)
		*(.glue_7t)
		*(.gnu.linkonce.t.*)
		. = ALIGN(4);
	} >FLASH AT>FLASH 

	.fini :
	{
		KEEP(*(SORT_NONE(.fini)))
		. = ALIGN(4);
	} >FLASH AT>FLASH

	PROVIDE( _etext = . );
	PROVIDE( _eitcm = . );	

	.preinit_array  :
	{
	  PROVIDE_HIDDEN (__preinit_array_start = .);
	  KEEP (*(.preinit_array))
	  PROVIDE_HIDDEN (__preinit_array_end = .);
	} >FLASH AT>FLASH 
	
	.init_array     :
	{
	  PROVIDE_HIDDEN (__init_array_start = .);
	  KEEP (*(SORT_BY_INIT_PRIORITY(.init_array.*) SORT_BY_INIT_PRIORITY(.ctors.*)))
	  KEEP (*(.init_array EXCLUDE_FILE (*crtbegin.o *crtbegin?.o *crtend.o *crtend?.o ) .ctors))
	  PROVIDE_HIDDEN (__init_array_end = .);
	} >FLASH AT>FLASH 
	
	.fini_array     :
	{
	  PROVIDE_HIDDEN (__fini_array_start = .);
	  KEEP (*(SORT_BY_INIT_PRIORITY(.fini_array.*) SORT_BY_INIT_PRIORITY(.dtors.*)))
	  KEEP (*(.fini_array EXCLUDE_FILE (*crtbegin.o *crtbegin?.o *crtend.o *crtend?.o ) .dtors))
	  PROVIDE_HIDDEN (__fini_array_end = .);
	} >FLASH AT>FLASH 
	
	.ctors          :
	{
	  /* gcc uses crtbegin.o to find the start of
	     the constructors, so we make sure it is
	     first.  Because this is a wildcard, it
	     doesn't matter if the user does not
	     actually link against crtbegin.o; the
	     linker won't look for a file to match a
	     wildcard.  The wildcard also means that it
	     doesn't matter which directory crtbegin.o
	     is in.  */
	  KEEP (*crtbegin.o(.ctors))
	  KEEP (*crtbegin?.o(.ctors))
	  /* We don't want to include the .ctor section from
	     the crtend.o file until after the sorted ctors.
	     The .ctor section from the crtend file contains the
	     end of ctors marker and it must be last */
	  KEEP (*(EXCLUDE_FILE (*crtend.o *crtend?.o ) .ctors))
	  KEEP (*(SORT(.ctors.*)))
	  KEEP (*(.ctors))
	} >FLASH AT>FLASH 
	
	.dtors          :
	{
	  KEEP (*crtbegin.o(.dtors))
	  KEEP (*crtbegin?.o(.dtors))
	  KEEP (*(EXCLUDE_FILE (*crtend.o *crtend?.o ) .dtors))
	  KEEP (*(SORT(.dtors.*)))
	  KEEP (*(.dtors))
	} >FLASH AT>FLASH 

	.dlalign :
	{
		. = ALIGN(4); 
		PROVIDE(_data_lma = .);
	} >FLASH AT>FLASH

	.data :
	{
		. = ALIGN(4); 
		PROVIDE(_data_vma = .);
    	*(.gnu.linkonce.r.*)
    	*(.data .data.*)
    	*(.gnu.linkonce.d.*)
		. = ALIGN(8);
    	PROVIDE( __global_pointer$ = . + 0x800 );
    	*(.sdata .sdata.*)
    	*(.gnu.linkonce.s.*)
    	. = ALIGN(8);
    	*(.srodata.cst16)
    	*(.srodata.cst8)
    	*(.srodata.cst4)
    	*(.srodata.cst2)
    	*(.srodata .srodata.*)
    	. = ALIGN(4);
		PROVIDE( _edata = .);
	} >RAM AT>FLASH

	.bss :
	{
		. = ALIGN(4);
		PROVIDE( _sbss = .);
  	    *(.sbss*)
        *(.gnu.linkonce.sb.*)
		*(.bss*)
     	*(.gnu.linkonce.b.*)		
		*(COMMON*)
		. = ALIGN(4);
	} >RAM AT>FLASH

    .p3_uart_tx_storage (NOLOAD) :
    {
        . = ALIGN(4);
        __p3_overlay_start = .;
        KEEP(*(.p3_uart_tx_storage))
        . = ALIGN(4);
        __p3_uart_tx_end = .;
    } >RAM

    OVERLAY __p3_overlay_start : NOCROSSREFS
        AT (ALIGN(_data_lma + SIZEOF(.data), 4))
    {
        .p3_flashcode
        {
            __p3_flash_start = .;
            *(.p3_flashcode)
            *(.p3_flashcode.*)
            . = ALIGN(4);
            __p3_flash_end = .;
        }
        .p3_controlcode
        {
            __p3_control_start = .;
            *(.p3_controlcode)
            *(.p3_controlcode.*)
            . = ALIGN(4);
            __p3_control_end = .;
        }
    } >RAM
    __p3_flash_lma = LOADADDR(.p3_flashcode);
    __p3_control_lma = LOADADDR(.p3_controlcode);
    __p3_overlay_load_end = LOADADDR(.p3_controlcode) + SIZEOF(.p3_controlcode);
    __p3_overlay_end = MAX(__p3_uart_tx_end, .);
    . = __p3_overlay_end;
    PROVIDE(_ebss = .);

    ASSERT(SIZEOF(.p3_uart_tx_storage) == 1024, "P3 shared UART TX storage must be exactly 1024 bytes")
    ASSERT(SIZEOF(.p3_flashcode) <= 1024, "P3 Flash code exceeds its 1KiB overlay")
    ASSERT(SIZEOF(.p3_controlcode) <= 1024, "P3 control code exceeds its 1KiB overlay")
    ASSERT(__p3_overlay_load_end <= ORIGIN(FLASH) + LENGTH(FLASH), "P3 overlay Flash image overlaps configuration pages")

	PROVIDE( _end = _ebss);
	PROVIDE( end = . );
	
	__stack_size = 1024;
	__stack_bottom = ORIGIN(RAM) + LENGTH(RAM) - __stack_size;
	ASSERT(_ebss <= __stack_bottom, "RAM globals/highcode overlap the reserved 1KiB stack")
	.stack __stack_bottom (NOLOAD) :
	{
		. = ALIGN(4);
		. = . + __stack_size;
		PROVIDE(_eusrstack = . );
	} >RAM  
}



