SECTIONS {
  .blank 0x08065258 : SUBALIGN(2) { *(.blank) }
  .p65302 0x08065302 : SUBALIGN(2) { *(.p65302) }
  .p65324 0x08065324 : SUBALIGN(2) { *(.p65324) }
  .p6533a 0x0806533a : SUBALIGN(2) { *(.p6533a) }
  .p6534a 0x0806534a : SUBALIGN(2) { *(.p6534a) }
  .p65368 0x08065368 : SUBALIGN(2) { *(.p65368) }
  .p65380 0x08065380 : SUBALIGN(2) { *(.p65380) }
  .p653a2 0x080653a2 : SUBALIGN(2) { *(.p653a2) }
  .p653b0 0x080653b0 : SUBALIGN(2) { *(.p653b0) }
  .p6546c 0x0806546c : SUBALIGN(2) { *(.p6546c) }
  .p654fc 0x080654fc : SUBALIGN(2) { *(.p654fc) }
  .p6553c 0x0806553c : SUBALIGN(2) { *(.p6553c) }
  .p65560 0x08065560 : SUBALIGN(2) { *(.p65560) }
  .p6557e 0x0806557e : SUBALIGN(2) { *(.p6557e) }
  .p6564c 0x0806564c : SUBALIGN(2) { *(.p6564c) }
  .p656ca 0x080656ca : SUBALIGN(2) { *(.p656ca) }
  .p65750 0x08065750 : SUBALIGN(2) { *(.p65750) }
  .p65918 0x08065918 : SUBALIGN(2) { *(.p65918) }
  /DISCARD/ : { *(.identify) *(.erase) *(.program) }
}
