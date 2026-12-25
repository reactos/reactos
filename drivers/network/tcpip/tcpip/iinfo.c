/*
 * COPYRIGHT:   See COPYING in the top level directory
 * PROJECT:     ReactOS TCP/IP protocol driver
 * FILE:        tcpip/iinfo.c
 * PURPOSE:     Per-interface information.
 * PROGRAMMERS: Art Yerkes
 * REVISIONS:
 *   CSH 01/08-2000 Created
 */

#include "precomp.h"

#include <ipifcons.h>

/* See iptypes.h */
#define MAX_ADAPTER_DESCRIPTION_LENGTH 128

TDI_STATUS InfoTdiQueryGetInterfaceMIB(TDIEntityID ID,
				       PIP_INTERFACE Interface,
				       PNDIS_BUFFER Buffer,
				       PUINT BufferSize) {
    TDI_STATUS Status = TDI_INVALID_REQUEST;
    IFEntry* OutData;
    PLAN_ADAPTER IF;
    PCHAR IFDescr;
    ULONG Size;
    ULONG Medium;
    NDIS_STATUS NdisStatus;

    if (!Interface)
        return TDI_INVALID_PARAMETER;

    IF = (PLAN_ADAPTER)Interface->Context;

    TI_DbgPrint(DEBUG_INFO,
		("Getting IFEntry MIB (IF %08x LA %08x) (%04x:%d)\n",
		 Interface, IF, ID.tei_entity, ID.tei_instance));

    OutData = ExAllocatePoolWithTag( NonPagedPool, FIELD_OFFSET(IFEntry, if_descr[MAX_ADAPTER_DESCRIPTION_LENGTH + 1]), OUT_DATA_TAG );

    if( !OutData ) return TDI_NO_RESOURCES; /* Out of memory */

    RtlZeroMemory( OutData, FIELD_OFFSET(IFEntry, if_descr[MAX_ADAPTER_DESCRIPTION_LENGTH + 1]));

    OutData->if_index = Interface->Index;
    /* viz: tcpip keeps those indices */
    OutData->if_type = Interface ==
        Loopback ? MIB_IF_TYPE_LOOPBACK : MIB_IF_TYPE_OTHER;
    OutData->if_mtu = Interface->MTU;
    TI_DbgPrint(DEBUG_INFO,
		("Getting interface speed\n"));
    OutData->if_physaddrlen = Interface->AddressLength;
    OutData->if_adminstatus = MIB_IF_ADMIN_STATUS_UP;
    /* NDIS_HARDWARE_STATUS -> ROUTER_CONNECTION_STATE */
    GetInterfaceConnectionStatus( Interface, &OutData->if_operstatus );

    IFDescr = (PCHAR)&OutData->if_descr[0];

    if( IF ) {
        if (OutData->if_type == MIB_IF_TYPE_OTHER)
        {
            NdisStatus = NDISCall(IF,
                                  NdisRequestQueryInformation,
                                  OID_GEN_PHYSICAL_MEDIUM,
                                  &Medium,
                                  sizeof(ULONG));
            if (NdisStatus == NDIS_STATUS_SUCCESS)
            {
                switch (Medium)
                {
#if 0
                    case NdisPhysicalMediumUnspecified:
#endif
                    case NdisPhysicalMediumWirelessLan:
                        /* Win2003: MIB_IF_TYPE_ETHERNET; Vista+: IF_TYPE_IEEE80211 */
#if (_WIN32_WINNT >= _WIN32_WINNT_VISTA)
                        OutData->if_type = IF_TYPE_IEEE80211;
#else
                        OutData->if_type = MIB_IF_TYPE_ETHERNET;
#endif
                        break;
#if 0
                    case NdisPhysicalMediumCableModem:
                    case NdisPhysicalMediumPhoneLine:
                    case NdisPhysicalMediumPowerLine:
                    case NdisPhysicalMediumDSL:
                    case NdisPhysicalMediumFibreChannel:
                    case NdisPhysicalMedium1394:
                    case NdisPhysicalMediumWirelessWan:
#endif
#if (_WIN32_WINNT >= _WIN32_WINNT_VISTA)
                    /* NDIS 6.0+ (Vista+) */
                    case NdisPhysicalMediumNative802_11:
                        OutData->if_type = IF_TYPE_IEEE80211;
                        break;
#endif
#if 0
                    case NdisPhysicalMediumBluetooth:
                    case NdisPhysicalMediumInfiniband:
                    case NdisPhysicalMediumWiMax:
                    case NdisPhysicalMediumUWB:
#endif
                    case NdisPhysicalMedium802_3:
                        OutData->if_type = MIB_IF_TYPE_ETHERNET;
                        break;

                    case NdisPhysicalMedium802_5:
                        OutData->if_type = MIB_IF_TYPE_TOKENRING;
                        break;
#if 0
                    case NdisPhysicalMediumIrda:
                    case NdisPhysicalMediumWiredWAN:
                    case NdisPhysicalMediumWiredCoWan:
                    case NdisPhysicalMediumOther:
#endif
                }
            }
        }

        if (OutData->if_type == MIB_IF_TYPE_OTHER)
        {
            NdisStatus = NDISCall(IF,
                                  NdisRequestQueryInformation,
                                  OID_GEN_MEDIA_SUPPORTED,
                                  &Medium,
                                  sizeof(ULONG));
            if (NdisStatus == NDIS_STATUS_SUCCESS)
            {
                switch (Medium)
                {
                    case NdisMedium802_3:
                        OutData->if_type = MIB_IF_TYPE_ETHERNET;
                        break;

                    case NdisMedium802_5:
                        OutData->if_type = MIB_IF_TYPE_TOKENRING;
                        break;

                    case NdisMediumFddi:
                        OutData->if_type = MIB_IF_TYPE_FDDI;
                        break;
#if 0
                    case NdisMediumWan,
                    case NdisMediumLocalTalk:
                    case NdisMediumDix:
                    case NdisMediumArcnetRaw:
                    case NdisMediumArcnet878_2:
                    case NdisMediumAtm:
                    case NdisMediumWirelessWan:
                    case NdisMediumIrda:
                    case NdisMediumBpc:
                    case NdisMediumCoWan:
                    case NdisMedium1394:
#endif
                }
            }
        }

        GetInterfaceSpeed( Interface, (PUINT)&OutData->if_speed );
        TI_DbgPrint(DEBUG_INFO,
            ("IF Speed = %d * 100bps\n", OutData->if_speed));
        memcpy(OutData->if_physaddr, Interface->Address, Interface->AddressLength);
        TI_DbgPrint(DEBUG_INFO, ("Got HWAddr\n"));

        memcpy(&OutData->if_inoctets, &Interface->Stats, sizeof(SEND_RECV_STATS));

        NdisStatus = NDISCall(IF,
                              NdisRequestQueryInformation,
                              OID_GEN_XMIT_ERROR,
                              &OutData->if_outerrors,
                              sizeof(ULONG));
        if (NdisStatus != NDIS_STATUS_SUCCESS)
            OutData->if_outerrors = 0;

        TI_DbgPrint(DEBUG_INFO, ("OutErrors = %d\n", OutData->if_outerrors));

        NdisStatus = NDISCall(IF,
                              NdisRequestQueryInformation,
                              OID_GEN_RCV_ERROR,
                              &OutData->if_inerrors,
                              sizeof(ULONG));
        if (NdisStatus != NDIS_STATUS_SUCCESS)
            OutData->if_inerrors = 0;

        TI_DbgPrint(DEBUG_INFO, ("InErrors = %d\n", OutData->if_inerrors));
    }

    GetInterfaceName( Interface, IFDescr, MAX_ADAPTER_DESCRIPTION_LENGTH );

    TI_DbgPrint(DEBUG_INFO, ("Copied in name %s\n", IFDescr));
    OutData->if_descrlen = strlen(IFDescr);
    Size = FIELD_OFFSET(IFEntry, if_descr[OutData->if_descrlen + 1]);

    TI_DbgPrint(DEBUG_INFO, ("Finished IFEntry MIB (%04x:%d) size %d\n",
			    ID.tei_entity, ID.tei_instance, Size));

    Status = InfoCopyOut( (PCHAR)OutData, Size, Buffer, BufferSize );
    ExFreePoolWithTag( OutData, OUT_DATA_TAG );

    TI_DbgPrint(DEBUG_INFO,("Returning %x\n", Status));

    return Status;
}

TDI_STATUS InfoTdiQueryGetArptableMIB(TDIEntityID ID,
				      PIP_INTERFACE Interface,
				      PNDIS_BUFFER Buffer,
				      PUINT BufferSize) {
    NTSTATUS Status;
    ULONG NumNeighbors = NBCopyNeighbors( Interface, NULL );
    ULONG MemSize = NumNeighbors * sizeof(IPARP_ENTRY);
    PIPARP_ENTRY ArpEntries;

    if (MemSize != 0)
    {
        ArpEntries = ExAllocatePoolWithTag( NonPagedPool, MemSize, ARP_ENTRY_TAG );
        if( !ArpEntries ) return STATUS_NO_MEMORY;

        NBCopyNeighbors( Interface, ArpEntries );

        Status = InfoCopyOut( (PVOID)ArpEntries, MemSize, Buffer, BufferSize );

        ExFreePoolWithTag( ArpEntries, ARP_ENTRY_TAG );
    }
    else
    {
        Status = InfoCopyOut(NULL, 0, NULL, BufferSize);
    }

    return Status;
}

TDI_STATUS InfoTdiSetArptableMIB(PIP_INTERFACE IF, PVOID Buffer, UINT BufferSize)
{
    PIPARP_ENTRY ArpEntry = Buffer;
    IP_ADDRESS Address;
    PNEIGHBOR_CACHE_ENTRY NCE;

    if (!Buffer || BufferSize < sizeof(IPARP_ENTRY))
        return TDI_INVALID_PARAMETER;

    AddrInitIPv4(&Address, ArpEntry->LogAddr);

    if ((NCE = NBLocateNeighbor(&Address, IF)))
    {
        /* Update in place, routes may be using this entry */
        if (NCE->LinkAddressLength == ArpEntry->AddrSize)
        {
            NCE->EventTimer = 0;
            NBUpdateNeighbor(NCE, ArpEntry->PhysAddr, NUD_PERMANENT);
            NBDereferenceNeighbor(NCE);
            return TDI_SUCCESS;
        }

        NBRemoveNeighbor(NCE);
        NBDereferenceNeighbor(NCE);
    }

    NCE = NBAddNeighbor(IF,
                        &Address,
                        ArpEntry->PhysAddr,
                        ArpEntry->AddrSize,
                        NUD_PERMANENT,
                        0);
    if (!NCE)
        return TDI_INVALID_PARAMETER;

    NBDereferenceNeighbor(NCE);
    return TDI_SUCCESS;
}

VOID InsertTDIInterfaceEntity( PIP_INTERFACE Interface ) {
    AddEntity(IF_ENTITY, Interface, IF_MIB);

    AddEntity(AT_ENTITY, Interface,
              (Interface != Loopback) ? AT_ARP : AT_NULL);

    /* FIXME: This is probably wrong */
    AddEntity(CL_NL_ENTITY, Interface, CL_NL_IP);
}

VOID RemoveTDIInterfaceEntity( PIP_INTERFACE Interface ) {
    /* This removes all of them */
    RemoveEntityByContext(Interface);
}
