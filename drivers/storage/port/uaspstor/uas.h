/*
 * PROJECT:     ReactOS USB Attached SCSI Miniport Driver
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     USB Attached SCSI protocol definitions
 * COPYRIGHT:   Copyright 2026 Justin Miller <justin.miller@reactos.org>
 */

#pragma once

/* SCSI transparent command set over the UAS transport */
#define UAS_INTERFACE_SUBCLASS          0x06
#define UAS_INTERFACE_PROTOCOL          0x62

/* Follows each endpoint descriptor and gives the role of the pipe */
#define UAS_PIPE_USAGE_DESCRIPTOR_TYPE  0x24

#define UAS_PIPE_ID_COMMAND             0x01
#define UAS_PIPE_ID_STATUS              0x02
#define UAS_PIPE_ID_DATA_IN             0x03
#define UAS_PIPE_ID_DATA_OUT            0x04

/* Information unit identifiers */
#define UAS_IU_COMMAND                  0x01
#define UAS_IU_SENSE                    0x03
#define UAS_IU_RESPONSE                 0x04
#define UAS_IU_TASK_MANAGEMENT          0x05
#define UAS_IU_READ_READY               0x06
#define UAS_IU_WRITE_READY              0x07

/* Task attributes, bits 0 to 2 of UAS_COMMAND_IU.Attributes */
#define UAS_TASK_ATTRIBUTE_SIMPLE       0x00
#define UAS_TASK_ATTRIBUTE_HEAD_OF_QUEUE 0x01
#define UAS_TASK_ATTRIBUTE_ORDERED      0x02
#define UAS_TASK_ATTRIBUTE_ACA          0x04

/* Task management functions */
#define UAS_TMF_ABORT_TASK              0x01
#define UAS_TMF_ABORT_TASK_SET          0x02
#define UAS_TMF_CLEAR_TASK_SET          0x04
#define UAS_TMF_LOGICAL_UNIT_RESET      0x08
#define UAS_TMF_I_T_NEXUS_RESET         0x10
#define UAS_TMF_CLEAR_ACA               0x40
#define UAS_TMF_QUERY_TASK              0x80
#define UAS_TMF_QUERY_TASK_SET          0x81
#define UAS_TMF_QUERY_ASYNC_EVENT       0x82

/* Response codes */
#define UAS_RESPONSE_TMF_COMPLETE       0x00
#define UAS_RESPONSE_INVALID_IU         0x02
#define UAS_RESPONSE_TMF_NOT_SUPPORTED  0x04
#define UAS_RESPONSE_TMF_FAILED         0x05
#define UAS_RESPONSE_TMF_SUCCEEDED      0x08
#define UAS_RESPONSE_INCORRECT_LUN      0x09
#define UAS_RESPONSE_OVERLAPPED_TAG     0x0A

#include <pshpack1.h>

typedef struct _UAS_PIPE_USAGE_DESCRIPTOR
{
    UCHAR bLength;
    UCHAR bDescriptorType;
    UCHAR bPipeId;
    UCHAR bReserved;
} UAS_PIPE_USAGE_DESCRIPTOR, *PUAS_PIPE_USAGE_DESCRIPTOR;

/* Tags and lengths are big endian */
typedef struct _UAS_IU_HEADER
{
    UCHAR Id;
    UCHAR Reserved;
    UCHAR Tag[2];
} UAS_IU_HEADER, *PUAS_IU_HEADER;

typedef struct _UAS_COMMAND_IU
{
    UAS_IU_HEADER Header;
    UCHAR Attributes;
    UCHAR Reserved1;
    /* Bytes past the first 16, in dwords */
    UCHAR AdditionalCdbLength;
    UCHAR Reserved2;
    UCHAR Lun[8];
    UCHAR Cdb[16];
} UAS_COMMAND_IU, *PUAS_COMMAND_IU;

typedef struct _UAS_SENSE_IU
{
    UAS_IU_HEADER Header;
    UCHAR StatusQualifier[2];
    UCHAR Status;
    UCHAR Reserved[7];
    UCHAR Length[2];
    UCHAR SenseData[ANYSIZE_ARRAY];
} UAS_SENSE_IU, *PUAS_SENSE_IU;

/* Sense layout of the early UAS drafts, still used by some devices */
typedef struct _UAS_SENSE_IU_DRAFT
{
    UAS_IU_HEADER Header;
    UCHAR Status;
    UCHAR ServiceResponse;
    UCHAR Length[2];
    UCHAR SenseData[ANYSIZE_ARRAY];
} UAS_SENSE_IU_DRAFT, *PUAS_SENSE_IU_DRAFT;

typedef struct _UAS_RESPONSE_IU
{
    UAS_IU_HEADER Header;
    UCHAR AdditionalInfo[3];
    UCHAR ResponseCode;
} UAS_RESPONSE_IU, *PUAS_RESPONSE_IU;

typedef struct _UAS_TASK_MANAGEMENT_IU
{
    UAS_IU_HEADER Header;
    UCHAR Function;
    UCHAR Reserved;
    UCHAR ManagedTag[2];
    UCHAR Lun[8];
} UAS_TASK_MANAGEMENT_IU, *PUAS_TASK_MANAGEMENT_IU;

#include <poppack.h>
