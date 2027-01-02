/*
 * COPYRIGHT:        See COPYING in the top level directory
 * PROJECT:          ReactOS kernel
 * FILE:             drivers/net/afd/afd/bind.c
 * PURPOSE:          Ancillary functions driver
 * PROGRAMMER:       Art Yerkes (ayerkes@speakeasy.net)
 * UPDATE HISTORY:
 * 20040708 Created
 */

#include "afd.h"

NTSTATUS WarmSocketForBind( PAFD_FCB FCB, ULONG ShareType ) {
    NTSTATUS Status;

    AFD_DbgPrint(MID_TRACE,("Called (AF %u)\n",
                            FCB->LocalAddress->Address[0].AddressType));

    if( !FCB->TdiDeviceName.Length || !FCB->TdiDeviceName.Buffer ) {
        AFD_DbgPrint(MIN_TRACE,("Null Device\n"));
        return STATUS_NO_SUCH_DEVICE;
    }
    if( !FCB->LocalAddress ) {
        AFD_DbgPrint(MIN_TRACE,("No local address\n"));
        return STATUS_INVALID_PARAMETER;
    }

    Status = TdiOpenAddressFile(&FCB->TdiDeviceName,
                                FCB->LocalAddress,
                                ShareType,
                                &FCB->AddressFile.Handle,
                                &FCB->AddressFile.Object );
    if (!NT_SUCCESS(Status))
        return Status;

    if (FCB->Flags & AFD_ENDPOINT_CONNECTIONLESS)
    {
        /* A datagram must fit even when the queue limit is smaller. */
        if (!(FCB->Flags & AFD_ENDPOINT_RAW))
        {
            Status = TdiQueryMaxDatagramLength(FCB->AddressFile.Object, &FCB->MaxDatagramSize);
            if (NT_SUCCESS(Status) && !FCB->MaxDatagramSize)
                Status = STATUS_INVALID_BUFFER_SIZE;
        }

        if (NT_SUCCESS(Status) && !FCB->Recv.Window)
        {
            UINT Length = FCB->MaxDatagramSize ? FCB->MaxDatagramSize : FCB->Recv.Size;
            FCB->Recv.Window = ExAllocatePoolWithTag(PagedPool, Length, TAG_AFD_DATA_BUFFER);
            if (!FCB->Recv.Window)
                Status = STATUS_NO_MEMORY;
        }

        if (NT_SUCCESS(Status))
            Status = RefillDatagramBuffer(FCB);

        if (!NT_SUCCESS(Status))
        {
            /* No receive was posted. Release the address so bind can be retried. */
            ObDereferenceObject(FCB->AddressFile.Object);
            ZwClose(FCB->AddressFile.Handle);
            FCB->AddressFile.Object = NULL;
            FCB->AddressFile.Handle = INVALID_HANDLE_VALUE;
            if (FCB->Recv.Window)
            {
                ExFreePoolWithTag(FCB->Recv.Window, TAG_AFD_DATA_BUFFER);
                FCB->Recv.Window = NULL;
            }
            FCB->MaxDatagramSize = 0;
        }
    }

    AFD_DbgPrint(MID_TRACE,("Returning %x\n", Status));

    return Status;
}

NTSTATUS NTAPI
AfdBindSocket(PDEVICE_OBJECT DeviceObject, PIRP Irp,
              PIO_STACK_LOCATION IrpSp) {
    NTSTATUS Status = STATUS_SUCCESS;
    PFILE_OBJECT FileObject = IrpSp->FileObject;
    PAFD_FCB FCB = FileObject->FsContext;
    PAFD_BIND_DATA BindReq;
    HANDLE UserHandle = NULL;

    UNREFERENCED_PARAMETER(DeviceObject);

    AFD_DbgPrint(MID_TRACE,("Called\n"));

    if( !SocketAcquireStateLock( FCB ) ) return LostSocket( Irp );
    if( !(BindReq = LockRequest( Irp, IrpSp, FALSE, NULL )) )
        return UnlockAndMaybeComplete( FCB, STATUS_NO_MEMORY,
                                       Irp, 0 );
    
    if (FCB->SharedData.State != SOCKET_STATE_CREATED)
        return UnlockAndMaybeComplete(FCB, STATUS_INVALID_PARAMETER, Irp, 0);

    if (FCB->LocalAddress)
    {
        ExFreePoolWithTag(FCB->LocalAddress, TAG_AFD_TRANSPORT_ADDRESS);
    }

    FCB->LocalAddress = TaCopyTransportAddress( &BindReq->Address );

    if (!FCB->LocalAddress)
        return UnlockAndMaybeComplete(FCB, STATUS_NO_MEMORY, Irp, 0);

    Status = TdiBuildConnectionInfo(&FCB->AddressFrom, FCB->LocalAddress);
    if (NT_SUCCESS(Status))
    {
        Status = WarmSocketForBind(FCB, BindReq->ShareType);
        if (!NT_SUCCESS(Status))
        {
            ExFreePoolWithTag(FCB->AddressFrom, TAG_AFD_TDI_CONNECTION_INFORMATION);
            FCB->AddressFrom = NULL;
        }
    }
    AFD_DbgPrint(MID_TRACE,("FCB->Flags %x\n", FCB->Flags));

    if (NT_SUCCESS(Status))
    {
        Status = ObOpenObjectByPointer(FCB->AddressFile.Object,
                                       0,
                                       NULL,
                                       MAXIMUM_ALLOWED,
                                       *IoFileObjectType,
                                       Irp->RequestorMode,
                                       &UserHandle);
        if (NT_SUCCESS(Status))
            FCB->SharedData.State = SOCKET_STATE_BOUND;
    }

    /* MSAFD relies on us returning the address file handle in the IOSB */
    return UnlockAndMaybeComplete( FCB, Status, Irp,
                                   (ULONG_PTR)UserHandle);
}
