/* Exercise the firmware's NOLOAD initialization with real linker bounds.
   Keep the fake MMIO, clock and retained breadcrumbs outside the arena. */
SECTIONS {
  .bt_test_device (NOLOAD) : {
    *ble-test.o(.bss.bt_discovery .bss.bt_bond* .bss.bt_journal_error .bss.prefs .bss.read_error .bss.write_error .bss.registers .bss.fk .bss.fkb .bss.test_* .bss.rf_* .bss.vm_* .bss.receipt)
  }
  .bt_test_arena (NOLOAD) : {
    _ble_radio_start = .;
    *ble-test.o(.ble.dma.head)
    *ble-test.o(.bss.bb)
        *ble-test.o(.ble.dma.middle)
        *ble-test.o(.bss.fm1_ble_pll_tbl)
    *ble-test.o(.ble.dma.tail)
    *ble-test.o(.bss.*)
    _ble_radio_end = .;
  }
} INSERT BEFORE .bss;
