;; The power transition routines are replaced on Windows 10+ by a generic KdPower()
@ stdcall -version=0x501-0x603 KdD0Transition()
@ stdcall -version=0x501-0x603 KdD3Transition()
;; Always export this one for easier cross-platform testing.
@ stdcall KdPower(long ptr) ;-version=0xA00+

;; The separate initialization routines are replaced on Windows 10+ by a generic KdInitialize()
@ stdcall -version=0x501-0x603 KdDebuggerInitialize0(ptr)
@ stdcall -version=0x501-0x603 KdDebuggerInitialize1(ptr)
;; Always export this one for easier cross-platform testing.
@ stdcall KdInitialize(long ptr ptr) ;-version=0xA00+

@ stdcall KdReceivePacket(long ptr ptr ptr ptr)

;; The port state saving/restoring routines are deprecated on Windows 10+
@ stdcall -version=0x501-0x603 KdRestore(long)
@ stdcall -version=0x501-0x603 KdSave(long)

@ stdcall KdSendPacket(long ptr ptr ptr)

;; The KdSetHiberRange() signature changes on Windows 10+
;; Always export it for easier cross-platform testing.
;@ stdcall -version=0x602-0x603 KdSetHiberRange()
@ stdcall KdSetHiberRange(ptr) ;-version=0xA00+
