#ifndef _KDDLL_
#define _KDDLL_

typedef ULONG KDSTATUS;
#define KdPacketReceived     0
#define KdPacketTimedOut     1
#define KdPacketNeedsResend  2

NTSTATUS
NTAPI
KdDebuggerInitialize0(
    _In_opt_ PLOADER_PARAMETER_BLOCK LoaderBlock
);

NTSTATUS
NTAPI
KdDebuggerInitialize1(
    _In_opt_ PLOADER_PARAMETER_BLOCK LoaderBlock
);

KDSTATUS
NTAPI
KdReceivePacket(
    IN ULONG PacketType,
    OUT PSTRING MessageHeader,
    OUT PSTRING MessageData,
    OUT PULONG DataLength,
    IN OUT PKD_CONTEXT Context
);

NTSTATUS
NTAPI
KdRestore(
    IN BOOLEAN SleepTransition
);

NTSTATUS
NTAPI
KdSave(
    IN BOOLEAN SleepTransition
);

VOID
NTAPI
KdSendPacket(
    IN ULONG PacketType,
    IN PSTRING MessageHeader,
    IN PSTRING MessageData,
    IN OUT PKD_CONTEXT Context
);

NTSTATUS
NTAPI
KdD0Transition(
    VOID
);

NTSTATUS
NTAPI
KdD3Transition(
    VOID
);


#if (NTDDI_VERSION >= NTDDI_WIN8) || defined(__REACTOS__)

VOID
NTAPI
KdSetHiberRange(
#if (NTDDI_VERSION >= NTDDI_WIN10) || defined(__REACTOS__)
    _Inout_opt_ PKD_CONTEXT Context
#endif
);

#endif // (NTDDI_VERSION >= NTDDI_WIN8) || __REACTOS__

#if (NTDDI_VERSION >= NTDDI_WIN10) || defined(__REACTOS__)

NTSTATUS
NTAPI
KdPower(
    _In_ ULONG State,
    _Inout_opt_ PKD_CONTEXT Context
);

NTSTATUS
NTAPI
KdInitialize(
    _In_ ULONG Phase,
    _Inout_opt_ PVOID Buffer,
    _Inout_opt_ PKD_CONTEXT Context
);

#endif // (NTDDI_VERSION >= NTDDI_WIN10) || __REACTOS__

#endif
