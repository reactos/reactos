#pragma once

/* Taken from Wine with ConsoleWaitHandle appended. Not compatible with Windows */
typedef struct kernelbase_global_data
{
    struct mem_entry *mem_entries;
    struct mem_entry *mem_entries_end;
    HANDLE ConsoleWaitHandle;
} KERNELBASE_GLOBAL_DATA, *PKERNELBASE_GLOBAL_DATA;

PKERNELBASE_GLOBAL_DATA
WINAPI
KernelBaseGetGlobalData(VOID);
