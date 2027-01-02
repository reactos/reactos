/*
 * COPYRIGHT:        See COPYING in the top level directory
 * PROJECT:          ReactOS Win32k subsystem
 * PURPOSE:          General input functions
 * FILE:             win32ss/user/ntuser/input.c
 * PROGRAMERS:       Casper S. Hornstrup (chorns@users.sourceforge.net)
 *                   Rafal Harabien (rafalh@reactos.org)
 */

#include <win32k.h>
DBG_DEFAULT_CHANNEL(UserInput);

/* LastRITEventTickCount update cycle has been adjusted from 60s to 1s since NT6 */
#if (NTDDI_VERSION < NTDDI_VISTA)
#define LAST_RIT_EVENT_UPDATE_INTERVAL 60000UL
#else
#define LAST_RIT_EVENT_UPDATE_INTERVAL 1000UL
#endif

static
VOID NTAPI
RITReadApc(
    _In_ PVOID ApcContext,
    _In_ PIO_STATUS_BLOCK IoStatusBlock,
    _In_ ULONG Reserved);

/*
 * All threads attached to each other, directly or indirectly, share
 * a common input queue and must belong to the same desktop.
 *
 * We keep a reference count for each pair of attached threads since
 * AttachThreadInput can be called several times for the same pair.
 * On the last detach we have to check whether the two threads are
 * also attached indirectly through other threads.
 *
 * Since we also detach threads on thread termination, we'd rather
 * avoid allocating a new queue at that point. Instead, we reserve
 * an extra queue whenever we merge two groups of threads, giving
 * us N-1 spare queues for a group of N threads.
 */
typedef struct _ATTACHLINK
{
    LIST_ENTRY Entry;
    PTHREADINFO OtherThread;
    struct _ATTACHINFO *Pair;
} ATTACHLINK, *PATTACHLINK;

typedef struct _ATTACHINFO
{
    /* Each endpoint has one link in its thread's attachment list */
    ATTACHLINK Links[2];
    ULONG Count;
} ATTACHINFO, *PATTACHINFO;

/* GLOBALS *******************************************************************/

PTHREADINFO ptiRawInput;
PKTIMER MasterTimer = NULL;
LONG gKeyboardFlags;
PKEVENT gKeyboardUpdatesEvent;
PINPUT_DEVICE_INFO gpInputDeviceInfo = NULL;
PERESOURCE gpDeviceInfoListMutex = NULL;

static DWORD gNumberOfKeyboards = 0;
static DWORD LastInputTick = 0;
static PKEVENT gDeviceListChangedEvent;

/* FUNCTIONS *****************************************************************/

/*
 * IntLastInputTick
 *
 * Updates or gets last input tick count
 */
static DWORD FASTCALL
IntLastInputTick(BOOL bUpdate)
{
    if (bUpdate)
    {
        LastInputTick = EngGetTickCount32();
        if (gpsi)
        {
            gpsi->dwLastRITEventTickCount = LastInputTick;
            if (gpsi->dwLastRITEventTickCount - gpsi->dwLastSystemRITEventTickCountUpdate >
                LAST_RIT_EVENT_UPDATE_INTERVAL)
            {
                SharedUserData->LastSystemRITEventTickCount = LastInputTick;
                gpsi->dwLastSystemRITEventTickCountUpdate = LastInputTick;
            }
        }
    }
    return LastInputTick;
}

/*
 * DoTheScreenSaver
 *
 * Check if screensaver should be started and sends message to SAS window
 */
VOID FASTCALL
DoTheScreenSaver(VOID)
{
    DWORD Test, TO;

    if (gspv.iScrSaverTimeout > 0) // Zero means Off.
    {
        Test = EngGetTickCount32();
        Test = Test - LastInputTick;
        TO = 1000 * gspv.iScrSaverTimeout;
        if (Test > TO)
        {
            TRACE("Screensaver Message Start! Tick %lu Timeout %d \n", Test, gspv.iScrSaverTimeout);

            if (ppiScrnSaver) // We are or we are not the screensaver, prevent reentry...
            {
                if (!(ppiScrnSaver->W32PF_flags & W32PF_IDLESCREENSAVER))
                {
                    ppiScrnSaver->W32PF_flags |= W32PF_IDLESCREENSAVER;
                    ERR("Screensaver is Idle\n");
                }
            }
            else
            {
                PUSER_MESSAGE_QUEUE ForegroundQueue = UserFgGetInputQueue();
                if (ForegroundQueue && ForegroundQueue->spwndActive)
                    UserPostMessage(hwndSAS, WM_LOGONNOTIFY, LN_START_SCREENSAVE, 1); // lParam 1 == Secure
                else
                    UserPostMessage(hwndSAS, WM_LOGONNOTIFY, LN_START_SCREENSAVE, 0);
            }
        }
    }
}

/*
 * CreateInputDevice
 *
 * Create input device structure
 *
 */
static
PINPUT_DEVICE_INFO
CreateInputDevice(
    _In_ UCHAR DeviceType,
    _In_ PUNICODE_STRING DeviceName)
{
    PINPUT_DEVICE_INFO DeviceInfo;

    DeviceInfo = ExAllocatePoolWithTag(PagedPool, sizeof(*DeviceInfo) + DeviceName->Length + sizeof(UNICODE_NULL), USERTAG_PNP);
    if (!DeviceInfo)
    {
        ERR("Failed to allocate memory for INPUT_DEVICE_INFO\n");
        return NULL;
    }

    RtlZeroMemory(DeviceInfo, sizeof(*DeviceInfo));
    DeviceInfo->DeviceType = DeviceType;
    DeviceInfo->DeviceName.Buffer = (PWCH)(DeviceInfo + 1);
    DeviceInfo->DeviceName.MaximumLength = DeviceName->Length + sizeof(UNICODE_NULL);
    RtlCopyUnicodeString(&DeviceInfo->DeviceName, DeviceName);

    AcquireDeviceInfoListMutex();
    DeviceInfo->pNextDeviceInfo = gpInputDeviceInfo;
    gpInputDeviceInfo = DeviceInfo;
    ReleaseDeviceInfoListMutex();

    KeSetEvent(gDeviceListChangedEvent, EVENT_INCREMENT, FALSE);
    return DeviceInfo;
}

/*
 * OpenInputDevice
 *
 * Opens input device for asynchronous access
 */
static
NTSTATUS NTAPI
OpenInputDevice(
    _In_ PINPUT_DEVICE_INFO DeviceInfo)
{
    OBJECT_ATTRIBUTES ObjectAttributes;
    NTSTATUS Status;
    IO_STATUS_BLOCK Iosb;

    InitializeObjectAttributes(&ObjectAttributes,
                               &DeviceInfo->DeviceName,
                               OBJ_KERNEL_HANDLE,
                               NULL,
                               NULL);

    Status = ZwOpenFile(&DeviceInfo->Handle,
                        FILE_ALL_ACCESS,
                        &ObjectAttributes,
                        &Iosb,
                        0,
                        0);
    if (!NT_SUCCESS(Status))
    {
        ERR("ZwOpenFile('%wZ') failed with status 0x%08x\n", &DeviceInfo->DeviceName, Status);
        return Status;
    }

    if (DeviceInfo->DeviceType == RIM_TYPEKEYBOARD)
    {
        Status = ZwDeviceIoControlFile(DeviceInfo->Handle,
                                       NULL,
                                       NULL,
                                       NULL,
                                       &DeviceInfo->Iosb,
                                       IOCTL_KEYBOARD_QUERY_ATTRIBUTES,
                                       NULL, 0,
                                       &DeviceInfo->Keyboard.Attributes,
                                       sizeof(DeviceInfo->Keyboard.Attributes));
        if (!NT_SUCCESS(Status))
        {
            ERR("ZwDeviceIoControlFile('%wZ', IOCTL_KEYBOARD_QUERY_ATTRIBUTES) failed with status 0x%08x\n", &DeviceInfo->DeviceName, Status);
        }
        UserInitKeyboard(DeviceInfo->Handle);
        InterlockedOr(&gKeyboardFlags, KBD_UPDATE_LEDS | KBD_UPDATE_TYPEMATIC);
        KeSetEvent(gKeyboardUpdatesEvent, IO_NO_INCREMENT, FALSE);
    }
    else if (DeviceInfo->DeviceType == RIM_TYPEMOUSE)
    {
        Status = ZwDeviceIoControlFile(DeviceInfo->Handle,
                                       NULL,
                                       NULL,
                                       NULL,
                                       &DeviceInfo->Iosb,
                                       IOCTL_MOUSE_QUERY_ATTRIBUTES,
                                       NULL, 0,
                                       &DeviceInfo->Mouse.Attributes,
                                       sizeof(DeviceInfo->Mouse.Attributes));
        if (!NT_SUCCESS(Status))
        {
            ERR("ZwDeviceIoControlFile('%wZ', IOCTL_MOUSE_QUERY_ATTRIBUTES) failed with status 0x%08x\n", &DeviceInfo->DeviceName, Status);
        }
    }

    return STATUS_SUCCESS;
}

static
VOID
CloseInputDevice(
    _In_ PINPUT_DEVICE_INFO DeviceInfo)
{
    ASSERT(DeviceInfo->Handle);
    (void)ZwCancelIoFile(DeviceInfo->Handle, &DeviceInfo->Iosb);
    ObCloseHandle(DeviceInfo->Handle, KernelMode);
}

static
VOID
StartReadInputDevice(
    _In_ PINPUT_DEVICE_INFO DeviceInfo)
{
    PVOID Buffer;
    SIZE_T BufferSize;
    LARGE_INTEGER ByteOffset;

    ByteOffset.QuadPart = (LONGLONG)0;

    if (DeviceInfo->DeviceType == RIM_TYPEKEYBOARD)
    {
        Buffer = &DeviceInfo->Keyboard.Data,
        BufferSize = sizeof(DeviceInfo->Keyboard.Data);
    }
    else if (DeviceInfo->DeviceType == RIM_TYPEMOUSE)
    {
        Buffer = &DeviceInfo->Mouse.Data,
        BufferSize = sizeof(DeviceInfo->Mouse.Data);
    }
    else
        return;

    DeviceInfo->Status = ZwReadFile(
        DeviceInfo->Handle,
        NULL,
        RITReadApc,
        DeviceInfo,
        &DeviceInfo->Iosb,
        Buffer,
        BufferSize,
        &ByteOffset,
        NULL);
}

static
VOID NTAPI
RITReadApc(
    _In_ PVOID ApcContext,
    _In_ PIO_STATUS_BLOCK IoStatusBlock,
    _In_ ULONG Reserved)
{
    PINPUT_DEVICE_INFO DeviceInfo = ApcContext;

    if (DeviceInfo->Handle && NT_SUCCESS(IoStatusBlock->Status))
    {
        if (DeviceInfo->DeviceType == RIM_TYPEKEYBOARD)
        {
            TRACE("KeyboardEvent: %s %04x\n",
                  (DeviceInfo->Keyboard.Data.Flags & KEY_BREAK) ? "up" : "down",
                  DeviceInfo->Keyboard.Data.MakeCode);

            /* Set LastInputTick */
            IntLastInputTick(TRUE);

            /* Process data */
            UserEnterExclusive();
            UserProcessKeyboardInput(DeviceInfo, &DeviceInfo->Keyboard.Data);
            UserLeave();
        }
        else if (DeviceInfo->DeviceType == RIM_TYPEMOUSE)
        {
            TRACE("MouseEvent\n");

            /* Set LastInputTick */
            IntLastInputTick(TRUE);

            /* Process data */
            UserEnterExclusive();
            UserProcessMouseInput(DeviceInfo, &DeviceInfo->Mouse.Data);
            UserLeave();
        }
    }

    StartReadInputDevice(DeviceInfo);
}

static
VOID
ProcessDeviceChanges(
    VOID)
{
    PINPUT_DEVICE_INFO DeviceInfo;
    NTSTATUS Status;
    DWORD PreviousNumberOfKeyboards = gNumberOfKeyboards;
    DWORD NumberOfKeyboards = 0;
    DWORD NumberOfMice = 0;
    DWORD MaxNumberOfButtons = 0;
    BOOL HasMouseWheel = FALSE;
#if (_WIN32_WINNT >= 0x0600)
    BOOL HasHorizontalMouseWheel = FALSE;
#endif
    DWORD MaxFunctionKeys = 0;

    AcquireDeviceInfoListMutex();
    for (DeviceInfo = gpInputDeviceInfo; DeviceInfo; DeviceInfo = DeviceInfo->pNextDeviceInfo)
    {
        if (!DeviceInfo->Handle)
        {
            Status = OpenInputDevice(DeviceInfo);
            if (NT_SUCCESS(Status))
            {
                if (DeviceInfo->DeviceType == RIM_TYPEKEYBOARD)
                {
                    TRACE("Keyboard connected!\n");
                }
                else if (DeviceInfo->DeviceType == RIM_TYPEMOUSE)
                {
                    TRACE("Mouse connected!\n");
                }
                StartReadInputDevice(DeviceInfo);
            }
        }

        if (DeviceInfo->DeviceType == RIM_TYPEKEYBOARD)
        {
            NumberOfKeyboards++;

            if (DeviceInfo->Keyboard.Attributes.KeyboardIdentifier.Type == 4 /* Enhanced 101- or 102-key keyboard */ ||
                DeviceInfo->Keyboard.Attributes.KeyboardIdentifier.Type == 7 /* Japanese keyboard */ ||
                DeviceInfo->Keyboard.Attributes.KeyboardIdentifier.Type == 8 /* Korean keyboard */)
            {
                DWORD FunctionKeys = DeviceInfo->Keyboard.Attributes.NumberOfFunctionKeys;
                /* Keep current keyboard description */
                gKeyboardInfo = DeviceInfo->Keyboard.Attributes;
                if (FunctionKeys > MaxFunctionKeys)
                    MaxFunctionKeys = FunctionKeys;
            }
        }
        else if (DeviceInfo->DeviceType == RIM_TYPEMOUSE)
        {
            DWORD MouseIdentifier = DeviceInfo->Mouse.Attributes.MouseIdentifier & ~HORIZONTAL_WHEEL_PRESENT;
            DWORD NumberOfButtons = DeviceInfo->Mouse.Attributes.NumberOfButtons;

            NumberOfMice++;
            if (NumberOfButtons > MaxNumberOfButtons)
                MaxNumberOfButtons = NumberOfButtons;
            HasMouseWheel |= MouseIdentifier == WHEELMOUSE_I8042_HARDWARE
                          || MouseIdentifier == WHEELMOUSE_SERIAL_HARDWARE
                          || MouseIdentifier == WHEELMOUSE_HID_HARDWARE;
#if (_WIN32_WINNT >= 0x0600)
            HasHorizontalMouseWheel |= DeviceInfo->Mouse.Attributes.MouseIdentifier & HORIZONTAL_WHEEL_PRESENT;
#endif
        }
    }
    ReleaseDeviceInfoListMutex();

    /* Update metrics */
    gpsi->aiSysMet[SM_MOUSEPRESENT] = NumberOfMice > 0 ? 1 : 0;
    gpsi->aiSysMet[SM_CMOUSEBUTTONS] = MaxNumberOfButtons;
    gpsi->aiSysMet[SM_MOUSEWHEELPRESENT] = HasMouseWheel ? 1 : 0;
#if (_WIN32_WINNT >= 0x0600)
    gpsi->aiSysMet[SM_MOUSEHORIZONTALWHEELPRESENT] = HasHorizontalMouseWheel ? 1 : 0;
#endif
    /* FIXME: show/hide cursor depending of mouse presence */
    TRACE("Mouse present %u, buttons %u, wheel %u\n",
          gpsi->aiSysMet[SM_MOUSEPRESENT],
          gpsi->aiSysMet[SM_CMOUSEBUTTONS],
          gpsi->aiSysMet[SM_MOUSEWHEELPRESENT]);

    if (PreviousNumberOfKeyboards == 0 && NumberOfKeyboards > 0)
    {
        UserEnterExclusive();
        // Register the Window hotkey.
        UserRegisterHotKey(PWND_BOTTOM, IDHK_WINKEY, MOD_WIN, 0);
        // Register the Window Snap hotkey.
        UserRegisterHotKey(PWND_BOTTOM, IDHK_SNAP_LEFT, MOD_WIN, VK_LEFT);
        UserRegisterHotKey(PWND_BOTTOM, IDHK_SNAP_RIGHT, MOD_WIN, VK_RIGHT);
        UserRegisterHotKey(PWND_BOTTOM, IDHK_SNAP_UP, MOD_WIN, VK_UP);
        UserRegisterHotKey(PWND_BOTTOM, IDHK_SNAP_DOWN, MOD_WIN, VK_DOWN);
        // Register the debug hotkeys.
        SetDebugHotKeys();
        UserLeave();
    }
    else if (PreviousNumberOfKeyboards > 0 && NumberOfKeyboards == 0)
    {
        UserEnterExclusive();
        // Unregister the Window hotkey.
        UserUnregisterHotKey(PWND_BOTTOM, IDHK_WINKEY);
        // Unregister the Window Snap hotkey.
        UserUnregisterHotKey(PWND_BOTTOM, IDHK_SNAP_LEFT);
        UserUnregisterHotKey(PWND_BOTTOM, IDHK_SNAP_RIGHT);
        UserUnregisterHotKey(PWND_BOTTOM, IDHK_SNAP_UP);
        UserUnregisterHotKey(PWND_BOTTOM, IDHK_SNAP_DOWN);
        // Unregister the debug hotkeys.
        UserUnregisterHotKey(PWND_BOTTOM, IDHK_F12);
        UserUnregisterHotKey(PWND_BOTTOM, IDHK_SHIFTF12);
        UserLeave();
    }
    gNumberOfKeyboards = NumberOfKeyboards;
    gKeyboardInfo.NumberOfFunctionKeys = MaxFunctionKeys;
    TRACE("Keyboard type %u, subtype %u and number of func keys %u\n",
          gKeyboardInfo.KeyboardIdentifier.Type,
          gKeyboardInfo.KeyboardIdentifier.Subtype,
          gKeyboardInfo.NumberOfFunctionKeys);
}

static
VOID
ProcessKeyboardUpdates(
    VOID)
{
    PINPUT_DEVICE_INFO DeviceInfo;
    KEYBOARD_TYPEMATIC_PARAMETERS GlobalTypematic, LocalTypematic;
    IO_STATUS_BLOCK Iosb;
    DWORD Updates;

    Updates = InterlockedExchange(&gKeyboardFlags, 0);
    if (!Updates)
        return;

    RtlZeroMemory(&LocalTypematic, sizeof(LocalTypematic));
    RtlZeroMemory(&GlobalTypematic, sizeof(GlobalTypematic));
    GlobalTypematic.Rate = gspv.dwKbdSpeed;
    GlobalTypematic.Delay = gspv.iKbdDelay;

    AcquireDeviceInfoListMutex();
    for (DeviceInfo = gpInputDeviceInfo; DeviceInfo; DeviceInfo = DeviceInfo->pNextDeviceInfo)
    {
        if (!DeviceInfo->Handle || DeviceInfo->DeviceType != RIM_TYPEKEYBOARD)
            continue;

        if (Updates & KBD_UPDATE_LEDS)
        {
            /* Update the lights on the hardware */
            ZwDeviceIoControlFile(DeviceInfo->Handle,
                                  NULL,
                                  NULL,
                                  NULL,
                                  &Iosb,
                                  IOCTL_KEYBOARD_SET_INDICATORS,
                                  &gIndicators, sizeof(gIndicators),
                                  NULL, 0);
        }

        if (Updates & KBD_UPDATE_TYPEMATIC)
        {
            /* Update typematic */
#define CLAMP(v, lo, hi) ((v) < (lo) ? (lo) : (v) > (hi) ? (hi) : (v))
            LocalTypematic.Rate = CLAMP(GlobalTypematic.Rate,
                                        DeviceInfo->Keyboard.Attributes.KeyRepeatMinimum.Rate,
                                        DeviceInfo->Keyboard.Attributes.KeyRepeatMaximum.Rate);
            LocalTypematic.Delay = CLAMP(GlobalTypematic.Delay,
                                         DeviceInfo->Keyboard.Attributes.KeyRepeatMinimum.Delay,
                                         DeviceInfo->Keyboard.Attributes.KeyRepeatMaximum.Delay);
            ZwDeviceIoControlFile(DeviceInfo->Handle,
                                  NULL,
                                  NULL,
                                  NULL,
                                  &Iosb,
                                  IOCTL_KEYBOARD_SET_TYPEMATIC,
                                  &LocalTypematic, sizeof(LocalTypematic),
                                  NULL, 0);
        }
    }
    ReleaseDeviceInfoListMutex();
}

/*
 * RawInputThreadMain
 *
 * Reads data from input devices and supports win32 timers
 */
VOID NTAPI
RawInputThreadMain(VOID)
{
    PINPUT_DEVICE_INFO DeviceInfo;
    NTSTATUS Status;
    //LARGE_INTEGER WaitTimeout;
    PVOID WaitObjects[4], pSignaledObject = NULL;
    KWAIT_BLOCK WaitBlockArray[RTL_NUMBER_OF(WaitObjects)];
    PVOID ShutdownEvent;
    HWINSTA hWinSta;
    PINPUT_DEVICE_INFO Mouse;
    PINPUT_DEVICE_INFO Keyboard;
    UNICODE_STRING LegacyMouseName = RTL_CONSTANT_STRING(L"\\Device\\PointerClass0");
    UNICODE_STRING LegacyKeyboardName = RTL_CONSTANT_STRING(L"\\Device\\KeyboardClass0");

    gDeviceListChangedEvent = ExAllocatePoolWithTag(NonPagedPool, sizeof(*gDeviceListChangedEvent), USERTAG_PNP);
    ASSERT(gDeviceListChangedEvent);
    KeInitializeEvent(gDeviceListChangedEvent, SynchronizationEvent, FALSE);

    gKeyboardUpdatesEvent = ExAllocatePoolWithTag(NonPagedPool, sizeof(*gKeyboardUpdatesEvent), USERTAG_PNP);
    ASSERT(gKeyboardUpdatesEvent);
    KeInitializeEvent(gKeyboardUpdatesEvent, SynchronizationEvent, FALSE);

    //WaitTimeout.QuadPart = (LONGLONG)(-10000000);

    ptiRawInput = GetW32ThreadInfo();
    TRACE("Raw Input Thread %p\n", ptiRawInput);

    KeSetPriorityThread(&PsGetCurrentThread()->Tcb,
                        LOW_REALTIME_PRIORITY + 3);

    Status = ObOpenObjectByPointer(InputWindowStation,
                                   0,
                                   NULL,
                                   MAXIMUM_ALLOWED,
                                   ExWindowStationObjectType,
                                   UserMode,
                                   (PHANDLE)&hWinSta);
    if (NT_SUCCESS(Status))
    {
        UserSetProcessWindowStation(hWinSta);
    }
    else
    {
        ASSERT(FALSE);
        /* Failed to open the interactive winsta! What now? */
    }

    gpDeviceInfoListMutex = ExAllocatePoolWithTag(NonPagedPool, sizeof(*gpDeviceInfoListMutex), USERTAG_SYSTEM);
    ASSERT(gpDeviceInfoListMutex);
    Status = ExInitializeResourceLite(gpDeviceInfoListMutex);
    ASSERT(NT_SUCCESS(Status));

    Mouse = CreateInputDevice(RIM_TYPEMOUSE, &LegacyMouseName);
    ASSERT(Mouse);
    Keyboard = CreateInputDevice(RIM_TYPEKEYBOARD, &LegacyKeyboardName);
    ASSERT(Keyboard);

    UserEnterExclusive();
    StartTheTimers();
    UserLeave();

    PoRequestShutdownEvent(&ShutdownEvent);
    for (;;)
    {
        /* Reset WaitHandles array */
        WaitObjects[0] = ShutdownEvent;
        WaitObjects[1] = MasterTimer;
        WaitObjects[2] = gDeviceListChangedEvent;
        WaitObjects[3] = gKeyboardUpdatesEvent;

        Status = KeWaitForMultipleObjects(RTL_NUMBER_OF(WaitObjects),
                                          WaitObjects,
                                          WaitAny,
                                          UserRequest,
                                          KernelMode,
                                          TRUE,
                                          NULL,//&WaitTimeout,
                                          WaitBlockArray);

        if ((Status >= STATUS_WAIT_0) &&
            (Status < (STATUS_WAIT_0 + RTL_NUMBER_OF(WaitObjects))))
        {
            /* Some device has finished reading */
            pSignaledObject = WaitObjects[Status - STATUS_WAIT_0];

            if (pSignaledObject == gDeviceListChangedEvent)
            {
                ProcessDeviceChanges();
            }
            else if (pSignaledObject == gKeyboardUpdatesEvent)
            {
                ProcessKeyboardUpdates();
            }
            else if (pSignaledObject == MasterTimer)
            {
                ProcessTimers();
            }
            else if (pSignaledObject == ShutdownEvent)
            {
                break;
            }
            else ASSERT(FALSE);
        }
    }

    AcquireDeviceInfoListMutex();
    while (gpInputDeviceInfo)
    {
        DeviceInfo = gpInputDeviceInfo;
        gpInputDeviceInfo = DeviceInfo->pNextDeviceInfo;
        CloseInputDevice(DeviceInfo);
        ExFreePoolWithTag(DeviceInfo, USERTAG_PNP);
    }
    gpInputDeviceInfo = NULL;
    ReleaseDeviceInfoListMutex();

    ExDeleteResourceLite(gpDeviceInfoListMutex);
    ExFreePoolWithTag(gpDeviceInfoListMutex, USERTAG_SYSTEM);
    ExFreePoolWithTag(gDeviceListChangedEvent, USERTAG_PNP);
    ExFreePoolWithTag(gKeyboardUpdatesEvent, USERTAG_PNP);

    ERR("Raw Input Thread Exit!\n");
}

/*
 * InitInputImpl
 *
 * Inits input implementation
 */
CODE_SEG("INIT")
NTSTATUS
NTAPI
InitInputImpl(VOID)
{
    MasterTimer = ExAllocatePoolWithTag(NonPagedPool, sizeof(KTIMER), USERTAG_SYSTEM);
    if (!MasterTimer)
    {
        ERR("Failed to allocate memory\n");
        ASSERT(FALSE);
        return STATUS_UNSUCCESSFUL;
    }
    KeInitializeTimer(MasterTimer);

    return STATUS_SUCCESS;
}

BOOL FASTCALL
IntBlockInput(PTHREADINFO pti, BOOL BlockIt)
{
    PTHREADINFO OldBlock;
    ASSERT(pti);

    if(!pti->rpdesk || ((pti->TIF_flags & TIF_INCLEANUP) && BlockIt))
    {
        /*
         * Fail blocking if exiting the thread
         */

        return FALSE;
    }

    /*
     * FIXME: Check access rights of the window station
     *        e.g. services running in the service window station cannot block input
     */
    if(!ThreadHasInputAccess(pti) ||
       !IntIsActiveDesktop(pti->rpdesk))
    {
        EngSetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }

    ASSERT(pti->rpdesk);
    OldBlock = pti->rpdesk->BlockInputThread;
    if(OldBlock)
    {
        if(OldBlock != pti)
        {
            EngSetLastError(ERROR_ACCESS_DENIED);
            return FALSE;
        }
        pti->rpdesk->BlockInputThread = (BlockIt ? pti : NULL);
        return OldBlock == NULL;
    }

    pti->rpdesk->BlockInputThread = (BlockIt ? pti : NULL);
    return OldBlock == NULL;
}

BOOL
APIENTRY
NtUserBlockInput(
    BOOL BlockIt)
{
    BOOL ret;

    TRACE("Enter NtUserBlockInput\n");
    UserEnterExclusive();

    ret = IntBlockInput(PsGetCurrentThreadWin32Thread(), BlockIt);

    UserLeave();
    TRACE("Leave NtUserBlockInput, ret=%i\n", ret);

    return ret;
}

/**
 * @brief Collect the threads reachable from First with Removed omitted.
 */
static
VOID
UserInputpCollectGroup(
    _Inout_ PTHREADINFO First,
    _In_ PATTACHINFO Removed,
    _Out_ PLIST_ENTRY Group)
{
    PLIST_ENTRY Entry;
    PLIST_ENTRY Link;
    PTHREADINFO Thread;
    PATTACHLINK Attachment;

    ASSERT(IsListEmpty(&First->InputGroupLink));
    InitializeListHead(Group);

    /* The USER lock synchs use of the temp group links */
    InsertTailList(Group, &First->InputGroupLink);
    for (Entry = Group->Flink; Entry != Group; Entry = Entry->Flink)
    {
        Thread = CONTAINING_RECORD(Entry, THREADINFO, InputGroupLink);
        for (Link = Thread->InputAttachments.Flink;
             Link != &Thread->InputAttachments;
             Link = Link->Flink)
        {
            Attachment = CONTAINING_RECORD(Link, ATTACHLINK, Entry);
            if (Attachment->Pair != Removed &&
                IsListEmpty(&Attachment->OtherThread->InputGroupLink))
            {
                InsertTailList(Group, &Attachment->OtherThread->InputGroupLink);
            }
        }
    }
}

#if DBG
/**
 * @brief Validate the queue after its membership and foreground selection are settled.
 */
static
VOID
UserInputpValidateQueue(
    _In_ PDESKTOP Desktop,
    _In_ PUSER_MESSAGE_QUEUE Queue)
{
    ULONG ThreadCount = 0;
    ULONG SpareCount = 0;
    PUSER_MESSAGE_QUEUE Spare;
    PLIST_ENTRY MemberEntry;
    PLIST_ENTRY LinkEntry;
    PTHREADINFO Thread;
    PATTACHLINK Link;
    PATTACHLINK OtherLink;
    PATTACHINFO Pair;

    ASSERT(Queue->Desktop == (Desktop->ActiveMessageQueue == Queue ? Desktop : NULL));

    if (Queue->Desktop && Desktop->ForegroundThread)
    {
        ASSERT(Desktop->ForegroundThread->MessageQueue == Queue);
        ASSERT(Desktop->ForegroundThread->rpdesk == Desktop);
    }

    for (MemberEntry = Queue->Threads.Flink;
         MemberEntry != &Queue->Threads;
         MemberEntry = MemberEntry->Flink)
    {
        ThreadCount += 1;
        Thread = CONTAINING_RECORD(MemberEntry,
                                   THREADINFO,
                                   MessageQueueLink);

        ASSERT(Thread->MessageQueue == Queue);
        ASSERT(Thread->rpdesk == Desktop);
        ASSERT(IsListEmpty(&Thread->InputGroupLink));

        for (LinkEntry = Thread->InputAttachments.Flink;
             LinkEntry != &Thread->InputAttachments;
             LinkEntry = LinkEntry->Flink)
        {
            Link = CONTAINING_RECORD(LinkEntry, ATTACHLINK, Entry);
            Pair = Link->Pair;

            ASSERT(Pair->Count > 0);
            ASSERT(Link == &Pair->Links[0] || Link == &Pair->Links[1]);
            ASSERT(Link->OtherThread->MessageQueue == Queue);

            OtherLink = (Link == &Pair->Links[0]) ?
                &Pair->Links[1] :
                &Pair->Links[0];

            ASSERT(OtherLink->Pair == Pair && OtherLink->OtherThread == Thread);
            ASSERT(OtherLink->Entry.Flink->Blink == &OtherLink->Entry);
            ASSERT(OtherLink->Entry.Blink->Flink == &OtherLink->Entry);
        }
    }
    ASSERT(ThreadCount > 0 && ThreadCount == Queue->cThreads);

    for (Spare = Queue->SpareQueueList;
         Spare;
         Spare = Spare->SpareQueueList)
    {
        SpareCount += 1;
        ASSERT(SpareCount < ThreadCount);
    }
    ASSERT(SpareCount == ThreadCount - 1);
}
#else
#define UserInputpValidateQueue(Desktop, Queue) ((void)0)
#endif

static
VOID
UserInputpTransferQueueSpares(
    _Inout_ PUSER_MESSAGE_QUEUE Source,
    _Inout_ PUSER_MESSAGE_QUEUE Target,
    _In_ ULONG Count)
{
    PUSER_MESSAGE_QUEUE Spare;

    while (Count)
    {
        Spare = Source->SpareQueueList;
        ASSERT(Spare != NULL);
        Source->SpareQueueList = Spare->SpareQueueList;
        Spare->SpareQueueList = Target->SpareQueueList;
        Target->SpareQueueList = Spare;
        Count -= 1;
    }
}

static
VOID
UserInputpMergeQueues(
    _In_ PDESKTOP Desktop,
    _Inout_ PUSER_MESSAGE_QUEUE Source,
    _Inout_ PUSER_MESSAGE_QUEUE Target,
    _Inout_ PUSER_MESSAGE_QUEUE Spare)
{
    PTHREADINFO Thread;
    ULONG Count = Source->cThreads;
    BOOLEAN Foreground = Desktop->ActiveMessageQueue == Source;

    /* Each group has one spare queue per member after the first */
    Spare->SpareQueueList = Target->SpareQueueList;
    Target->SpareQueueList = Spare;
    UserInputpTransferQueueSpares(Source, Target, Count - 1);

    IntReferenceMessageQueue(Source);
    while (!IsListEmpty(&Source->Threads))
    {
        Thread = CONTAINING_RECORD(Source->Threads.Flink,
                                   THREADINFO,
                                   MessageQueueLink);
        MsqMoveThreadToQueue(Thread, Target);
    }

    MsqTransferInputState(Source, Target, Foreground);
    if (Foreground || Desktop->ActiveMessageQueue == Target)
    {
        UserFgSelectInputQueue(Desktop, Target);
    }
    MsqDestroyEmptyQueue(Source);
    UserInputpValidateQueue(Desktop, Target);
    IntDereferenceMessageQueue(Source);
}

static
VOID
UserInputpRemoveAttachment(
    _Inout_ PTHREADINFO From,
    _Inout_ PTHREADINFO To,
    _In_ PATTACHINFO Attachment)
{
    PUSER_MESSAGE_QUEUE Source = From->MessageQueue;
    PUSER_MESSAGE_QUEUE Target = NULL;
    PUSER_MESSAGE_QUEUE ForegroundQueue;
    PTHREADINFO Thread;
    PTHREADINFO ForegroundThread = NULL;
    PDESKTOP Desktop = From->rpdesk;
    LIST_ENTRY Group;
    PLIST_ENTRY Entry;
    BOOLEAN Foreground;

    ASSERT(Source == To->MessageQueue);
    ASSERT(Desktop && Desktop == To->rpdesk);
    Foreground = Desktop->ActiveMessageQueue == Source;
    if (Foreground)
    {
        /* Use the active window's thread to select the foreground queue after the split */
        if (Source->spwndActive)
        {
            ForegroundThread = Source->spwndActive->head.pti;
        }
        if (!ForegroundThread || (ForegroundThread->TIF_flags & TIF_INCLEANUP))
        {
            ForegroundThread = Desktop->ForegroundThread;
        }
    }

    UserInputpCollectGroup(From, Attachment, &Group);
    if (IsListEmpty(&To->InputGroupLink))
    {
        /* Detaching uses a spare so thread exit needs no allocating */
        Target = Source->SpareQueueList;
        ASSERT(Target != NULL);
        Source->SpareQueueList = Target->SpareQueueList;
        Target->SpareQueueList = NULL;
        MsqInitializeMessageQueue(Target);
    }

    RemoveEntryList(&Attachment->Links[0].Entry);
    RemoveEntryList(&Attachment->Links[1].Entry);
    ExFreePoolWithTag(Attachment, USERTAG_ATTACHINFO);

    while (!IsListEmpty(&Group))
    {
        Entry = RemoveHeadList(&Group);
        Thread = CONTAINING_RECORD(Entry, THREADINFO, InputGroupLink);
        InitializeListHead(Entry);
        if (Target)
        {
            MsqMoveThreadToQueue(Thread, Target);
        }
    }

    if (!Target)
    {
        UserInputpValidateQueue(Desktop, Source);
        return;
    }

    /* Divide the remaining spares according to the new group sizes */
    UserInputpTransferQueueSpares(Source, Target, Target->cThreads - 1);
    MsqTransferInputState(Source, Target, FALSE);

    if (Foreground)
    {
        ForegroundQueue = Source;
        if (ForegroundThread && !(ForegroundThread->TIF_flags & TIF_INCLEANUP))
        {
            ForegroundQueue = ForegroundThread->MessageQueue;
        }
        UserFgSelectInputQueue(Desktop, ForegroundQueue);
    }

    UserInputpValidateQueue(Desktop, Source);
    UserInputpValidateQueue(Desktop, Target);

    /* MsqMoveThreadToQueue gave each member its own reference */
    IntDereferenceMessageQueue(Target);
}

/**
 * @brief Remove every attachment involving the thread, regardless of its count.
 */
VOID
FASTCALL
UserDetachAllThreadInput(_Inout_ PTHREADINFO Thread)
{
    PATTACHLINK Link;

    ASSERT(UserIsEnteredExclusive());
    while (!IsListEmpty(&Thread->InputAttachments))
    {
        Link = CONTAINING_RECORD(Thread->InputAttachments.Flink, ATTACHLINK, Entry);
        UserInputpRemoveAttachment(Thread, Link->OtherThread, Link->Pair);
    }
}

NTSTATUS
FASTCALL
UserAttachThreadInput(
    _Inout_ PTHREADINFO From,
    _Inout_ PTHREADINFO To,
    _In_ BOOL Attach)
{
    PATTACHINFO Pair = NULL;
    PATTACHLINK Link;
    PLIST_ENTRY Entry;
    PUSER_MESSAGE_QUEUE Spare = NULL;
    MSG Message;

    ASSERT(UserIsEnteredExclusive());

    if (From == To)
    {
        return STATUS_INVALID_PARAMETER;
    }

    if (!From->rpdesk ||
        From->rpdesk != To->rpdesk ||
        (From->TIF_flags | To->TIF_flags) & (TIF_DONTATTACHQUEUE | TIF_INCLEANUP) ||
        !From->MessageQueue ||
        !To->MessageQueue)
    {
        return STATUS_ACCESS_DENIED;
    }

    for (Entry = From->InputAttachments.Flink;
         Entry != &From->InputAttachments;
         Entry = Entry->Flink)
    {
        Link = CONTAINING_RECORD(Entry, ATTACHLINK, Entry);
        if (Link->OtherThread == To)
        {
            Pair = Link->Pair;
            break;
        }
    }

    if (Attach)
    {
        if (Pair)
        {
            if (Pair->Count == MAXULONG)
            {
                return STATUS_INTEGER_OVERFLOW;
            }
            Pair->Count += 1;
        }
        else
        {
            Pair = ExAllocatePoolWithTag(PagedPool, sizeof(*Pair), USERTAG_ATTACHINFO);
            if (!Pair)
            {
                return STATUS_NO_MEMORY;
            }

            /* Reserve the queue before linking two previously separate groups */
            if (From->MessageQueue != To->MessageQueue)
            {
                Spare = MsqAllocateMessageQueue();
                if (!Spare)
                {
                    ExFreePoolWithTag(Pair, USERTAG_ATTACHINFO);
                    return STATUS_NO_MEMORY;
                }
            }

            Pair->Count = 1;
            Pair->Links[0].OtherThread = To;
            Pair->Links[0].Pair = Pair;
            Pair->Links[1].OtherThread = From;
            Pair->Links[1].Pair = Pair;

            InsertTailList(&From->InputAttachments, &Pair->Links[0].Entry);
            InsertTailList(&To->InputAttachments, &Pair->Links[1].Entry);

            if (Spare)
            {
                UserInputpMergeQueues(From->rpdesk, From->MessageQueue, To->MessageQueue, Spare);
            }
            else
            {
                UserInputpValidateQueue(From->rpdesk, From->MessageQueue);
            }
        }
    }
    else
    {
        if (!Pair)
        {
            return STATUS_INVALID_PARAMETER;
        }

        Pair->Count -= 1;
        if (!Pair->Count)
        {
            UserInputpRemoveAttachment(From, To, Pair);
        }
    }

    /* On split the new queue received the async key state at initialization */
    RtlCopyMemory(To->MessageQueue->afKeyState, gafAsyncKeyState, sizeof(gafAsyncKeyState));
    To->MessageQueue->msgDblClk.message = 0;

    /* Update the cursor after all queue assignments are complete */
    Message.message = WM_MOUSEMOVE;
    Message.wParam = UserGetMouseButtonsState();
    Message.lParam = MAKELPARAM(gpsi->ptCursor.x, gpsi->ptCursor.y);
    Message.pt = gpsi->ptCursor;
    co_MsqInsertMouseMessage(&Message, 0, 0, TRUE);

    return STATUS_SUCCESS;
}

BOOL
APIENTRY
NtUserAttachThreadInput(
    IN DWORD idAttach,
    IN DWORD idAttachTo,
    IN BOOL fAttach)
{
  NTSTATUS Status;
  PTHREADINFO pti, ptiTo;
  BOOL Ret = FALSE;

  UserEnterExclusive();
  TRACE("Enter NtUserAttachThreadInput %s\n",(fAttach ? "TRUE" : "FALSE" ));

  pti = IntTID2PTI(UlongToHandle(idAttach));
  ptiTo = IntTID2PTI(UlongToHandle(idAttachTo));

  if ( !pti || !ptiTo )
  {
     TRACE("AttachThreadInput pti or ptiTo NULL.\n");
     EngSetLastError(ERROR_INVALID_PARAMETER);
     goto Exit;
  }

  Status = UserAttachThreadInput( pti, ptiTo, fAttach);
  if (!NT_SUCCESS(Status))
  {
     TRACE("AttachThreadInput Error Status 0x%x. \n",Status);
     EngSetLastError(RtlNtStatusToDosError(Status));
  }
  else Ret = TRUE;

Exit:
  TRACE("Leave NtUserAttachThreadInput, ret=%d\n",Ret);
  UserLeave();
  return Ret;
}

/*
 * NtUserSendInput
 *
 * Generates input events from software
 */
UINT
APIENTRY
NtUserSendInput(
    UINT nInputs,
    LPINPUT pInput,
    INT cbSize)
{
    PTHREADINFO pti;
    UINT uRet = 0;

    TRACE("Enter NtUserSendInput\n");
    UserEnterExclusive();

    pti = PsGetCurrentThreadWin32Thread();
    ASSERT(pti);

    if (!pti->rpdesk)
    {
        goto cleanup;
    }

    if (!nInputs || !pInput || cbSize != sizeof(INPUT))
    {
        EngSetLastError(ERROR_INVALID_PARAMETER);
        goto cleanup;
    }

    /*
     * FIXME: Check access rights of the window station
     *        e.g. services running in the service window station cannot block input
     */
    if (!ThreadHasInputAccess(pti) ||
        !IntIsActiveDesktop(pti->rpdesk))
    {
        EngSetLastError(ERROR_ACCESS_DENIED);
        goto cleanup;
    }

    while (nInputs--)
    {
        INPUT SafeInput;
        NTSTATUS Status;

        Status = MmCopyFromCaller(&SafeInput, pInput++, sizeof(INPUT));
        if (!NT_SUCCESS(Status))
        {
            SetLastNtError(Status);
            goto cleanup;
        }

        switch (SafeInput.type)
        {
            case INPUT_MOUSE:
                if (UserSendMouseInput(&SafeInput.mi, TRUE))
                    uRet++;
                break;
            case INPUT_KEYBOARD:
                if (UserSendKeyboardInput(&SafeInput.ki, TRUE))
                    uRet++;
                break;
            case INPUT_HARDWARE:
                FIXME("INPUT_HARDWARE not supported!\n");
                break;
            default:
                ERR("SendInput(): Invalid input type: 0x%x\n", SafeInput.type);
                break;
        }
    }

cleanup:
    TRACE("Leave NtUserSendInput, ret=%u\n", uRet);
    UserLeave();
    return uRet;
}

/* EOF */
