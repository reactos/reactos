//======================================================================
//
// Formatx
//
// Copyright (c) 1998 Mark Russinovich
// Systems Internals
// http://www.sysinternals.com
//
// Format clone that demonstrates the use of the FMIFS file system
// utility library.
//
// --------------------------------------------------------------------
//
// This software is free software; you can redistribute it and/or
// modify it under the terms of the GNU Library General Public License as
// published by the Free Software Foundation; either version 2 of the
// License, or (at your option) any later version.
//
// This software is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
// Library General Public License for more details.
//
// You should have received a copy of the GNU Library General Public
// License along with this software; see the file COPYING.LIB. If
// not, write to the Free Software Foundation, Inc., 675 Mass Ave,
// Cambridge, MA 02139, USA.
//
// --------------------------------------------------------------------
//
// 1999 February (Emanuele Aliberti)
//      Adapted for ReactOS and lcc-win32.
//
// 1999 April (Emanuele Aliberti)
//      Adapted for ReactOS and egcs.
//
// 2003 April (Casper S. Hornstrup)
//      Reintegration.
//
//======================================================================

#include <stdio.h>

/* PSDK/NDK Headers */
#define WIN32_NO_STATUS
#include <windef.h>
#include <winbase.h>

#include <conutils.h>

#define NTOS_MODE_USER
#include <ndk/rtlfuncs.h>

/* FMIFS Public Header */
#include <fmifs/fmifs.h>

#include "resource.h"

#define FMIFS_IMPORT_DLL

/* The maximum volume label length is 32 characters */
#define MAX_LABEL_LENGTH 32

// Globals
BOOL    Error = FALSE;

// Switches
BOOL    QuickFormat = FALSE;
DWORD   ClusterSize = 0;
BOOL    CompressDrive = FALSE;
BOOL    GotALabel = FALSE;
PWCHAR  Label = L"";
PWCHAR  Drive = NULL;
PWCHAR  FileSystem = L"FAT";

WCHAR   RootDirectory[MAX_PATH];

#ifndef FMIFS_IMPORT_DLL
//
// Functions in FMIFS.DLL
//
PFORMATEX FormatEx;
PENABLEVOLUMECOMPRESSION EnableVolumeCompression;
PQUERYAVAILABLEFILESYSTEMFORMAT QueryAvailableFileSystemFormat;
#endif


//
// Size array
//
typedef struct {
    WCHAR SizeString[16];
    DWORD ClusterSize;
} SIZEDEFINITION, *PSIZEDEFINITION;

SIZEDEFINITION LegalSizes[] = {
    { L"512", 512 },
    { L"1024", 1024 },
    { L"2048", 2048 },
    { L"4096", 4096 },
    { L"8192", 8192 },
    { L"16K", 16384 },
    { L"32K", 32768 },
    { L"64K", 65536 },
    { L"128K", 65536 * 2 },
    { L"256K", 65536 * 4 },
    { L"", 0 },
};


//----------------------------------------------------------------------
//
// PrintWin32Error
//
// Takes the win32 error code and prints the text version.
//
//----------------------------------------------------------------------
static VOID PrintWin32Error(UINT Message, DWORD ErrorCode)
{
    PCWSTR pszMsg;
    INT Len;

    Len = LoadStringW(NULL, Message, (PWSTR)&pszMsg, 0);
    if (Len > 0)
        ConPrintf(StdErr, L"%.*s: ", Len, pszMsg);

    ConMsgPuts(StdErr, FORMAT_MESSAGE_FROM_SYSTEM,
               NULL, ErrorCode, LANG_USER_DEFAULT);
    ConPuts(StdErr, L"\n");
}


//----------------------------------------------------------------------
//
// ParseCommandLine
//
// Get the switches.
//
//----------------------------------------------------------------------
static int ParseCommandLine(int argc, WCHAR *argv[])
{
    int i, j;
    BOOLEAN gotFormat = FALSE;
    BOOLEAN gotQuick = FALSE;
    BOOLEAN gotSize = FALSE;
    BOOLEAN gotLabel = FALSE;
    BOOLEAN gotCompressed = FALSE;

    for (i = 1; i < argc; i++)
    {
        switch (argv[i][0])
        {
            case L'/': case L'-':
            {
                if (!_wcsnicmp(&argv[i][1], L"FS:", 3))
                {
                    if (gotFormat) return -1;
                    FileSystem = _wcsupr(&argv[i][4]); // Uppercase in place.
                    gotFormat = TRUE;
                }
                else if (!_wcsnicmp(&argv[i][1], L"A:", 2))
                {
                    if (gotSize) return -1;
                    j = 0;
                    while (LegalSizes[j].ClusterSize &&
                           _wcsicmp(LegalSizes[j].SizeString, &argv[i][3]))
                    {
                        j++;
                    }

                    if (!LegalSizes[j].ClusterSize) return i;
                    ClusterSize = LegalSizes[j].ClusterSize;
                    gotSize = TRUE;
                }
                else if (!_wcsnicmp(&argv[i][1], L"V:", 2))
                {
                    if (gotLabel) return -1;
                    Label = &argv[i][3];
                    gotLabel = TRUE;
                    GotALabel = TRUE;
                }
                else if (!_wcsicmp(&argv[i][1], L"Q"))
                {
                    if (gotQuick) return -1;
                    QuickFormat = TRUE;
                    gotQuick = TRUE;
                }
                else if (!_wcsicmp(&argv[i][1], L"C"))
                {
                    if (gotCompressed) return -1;
                    CompressDrive = TRUE;
                    gotCompressed = TRUE;
                }
                else
                {
                    return i;
                }
                break;
            }

            default:
            {
                if (Drive) return i;
                if (argv[i][1] != L':') return i;

                Drive = argv[i];
                break;
            }
        }
    }
    return 0;
}

//----------------------------------------------------------------------
//
// FormatExCallback
//
// The file system library will call us back with commands that we
// can interpret. If we wanted to halt the chkdsk we could return FALSE.
//
//----------------------------------------------------------------------
BOOLEAN WINAPI
FormatExCallback(
    CALLBACKCOMMAND Command,
    ULONG Modifier,
    PVOID Argument)
{
    PDWORD      percent;
    PTEXTOUTPUT output;
    PBOOLEAN    status;

    //
    // We get other types of commands, but we don't have to pay attention to them
    //
    switch (Command)
    {
        case PROGRESS:
            percent = (PDWORD)Argument;
            ConResPrintf(StdOut, STRING_COMPLETE, *percent);
            break;

        case OUTPUT:
            output = (PTEXTOUTPUT)Argument;
            ConPrintf(StdOut, L"%S\n", output->Output);
            break;

        case DONE:
            status = (PBOOLEAN)Argument;
            if (*status == FALSE)
            {
                ConResPuts(StdErr, STRING_FORMAT_FAIL);
                Error = TRUE;
            }
            break;

        case DONEWITHSTRUCTURE:
        case UNKNOWN2:
        case UNKNOWN3:
        case UNKNOWN4:
        case UNKNOWN5:
        case INSUFFICIENTRIGHTS:
        case FSNOTSUPPORTED:
        case VOLUMEINUSE:
        case UNKNOWN9:
        case UNKNOWNA:
        case UNKNOWNC:
        case UNKNOWND:
        case STRUCTUREPROGRESS:
        case CLUSTERSIZETOOSMALL:
            ConResPuts(StdErr, STRING_NO_SUPPORT);
            return FALSE;
    }
    return TRUE;
}

#ifndef FMIFS_IMPORT_DLL
//----------------------------------------------------------------------
//
// LoadFMIFSEntryPoints
//
// Loads FMIFS.DLL and locates the entry point(s) we are going to use
//
//----------------------------------------------------------------------
static BOOLEAN LoadFMIFSEntryPoints(VOID)
{
    HMODULE hFmifs = LoadLibraryW( L"fmifs.dll");
    if (hFmifs == NULL)
        return FALSE;

    FormatEx = (PFORMATEX)GetProcAddress(hFmifs, "FormatEx");
    if (!FormatEx)
    {
        FreeLibrary(hFmifs);
        return FALSE;
    }

    EnableVolumeCompression = (PENABLEVOLUMECOMPRESSION)GetProcAddress(hFmifs, "EnableVolumeCompression");
    if (!EnableVolumeCompression)
    {
        FreeLibrary(hFmifs);
        return FALSE;
    }

    QueryAvailableFileSystemFormat = (PQUERYAVAILABLEFILESYSTEMFORMAT)GetProcAddress(hFmifs, "QueryAvailableFileSystemFormat");
    if (!QueryAvailableFileSystemFormat)
    {
        FreeLibrary(hFmifs);
        return FALSE;
    }

    return TRUE;
}
#endif


//----------------------------------------------------------------------
//
// Usage
//
// Tell the user how to use the program
//
//----------------------------------------------------------------------
static VOID Usage(LPWSTR ProgramName)
{
    WCHAR szFormats[MAX_PATH];
    WCHAR szFormatW[MAX_PATH];
    DWORD Index = 0;
    BYTE dummy;
    BOOLEAN latestVersion;

    szFormats[0] = UNICODE_NULL;
    while (QueryAvailableFileSystemFormat(Index++, szFormatW, &dummy, &dummy, &latestVersion))
    {
        if (!latestVersion)
            continue;
        if (szFormats[0])
            wcscat(szFormats, L", ");

        wcscat(szFormats, szFormatW);
    }
    ConResPrintf(StdOut, STRING_HELP, ProgramName, szFormats);
}


//----------------------------------------------------------------------
//
// WMain
//
// Engine. Just get command line switches and fire off a format. This
// could also be done in a GUI like Explorer does when you select a
// drive and run a check on it.
//
// We do this in UNICODE because the chkdsk command expects PWCHAR
// arguments.
//
//----------------------------------------------------------------------
int wmain(int argc, WCHAR *argv[])
{
    int badArg;
    DEVICE_INFORMATION DeviceInformation;
    FMIFS_MEDIA_FLAG media = FMIFS_HARDDISK;
    DWORD driveType;
    WCHAR volumeName[80];
    WCHAR fileSystem[MAX_PATH+1];
    WCHAR szSize[128];
    WCHAR input[1024];
    DWORD serialNumber;
    ULARGE_INTEGER totalNumberOfBytes, totalNumberOfFreeBytes;
    DWORD dwError;

    /* Initialize the Console Standard Streams */
    ConInitStdStreams();

    ConPuts(StdOut,
        L"\n"
        L"Formatx v1.0 by Mark Russinovich\n"
        L"Systems Internals - http://www.sysinternals.com\n"
        L"ReactOS adaptation 1999 by Emanuele Aliberti\n\n");

#ifndef FMIFS_IMPORT_DLL
    //
    // Get function pointers
    //
    if (!LoadFMIFSEntryPoints())
    {
        ConResPuts(StdErr, STRING_FMIFS_FAIL);
        return -1;
    }
#endif

    //
    // Parse command line
    //
    badArg = ParseCommandLine(argc, argv);
    if (badArg)
    {
        ConResPrintf(StdErr, STRING_UNKNOW_ARG, argv[badArg]);
        Usage(argv[0]);
        return -1;
    }

    //
    // Get the drive's format
    //
    if (!Drive)
    {
        ConResPuts(StdErr, STRING_DRIVE_PARM);
        Usage(argv[0]);
        return -1;
    }
    else
    {
        wcscpy(RootDirectory, Drive);
    }
    RootDirectory[2] = L'\\';
    RootDirectory[3] = L'\0';

    //
    // See if the drive is removable or not
    //
    driveType = GetDriveTypeW(RootDirectory);
    switch (driveType)
    {
        case DRIVE_UNKNOWN:
        case DRIVE_NO_ROOT_DIR: // This case used to report STRING_NO_VOLUME, which has no ".\n".
            ConResPuts(StdErr, STRING_ERROR_DRIVE_TYPE);
            return -1;

        case DRIVE_REMOTE:
        case DRIVE_CDROM:
            ConResPuts(StdErr, STRING_NO_SUPPORT);
            return -1;

        case DRIVE_REMOVABLE:
            ConResPrintf(StdOut, STRING_INSERT_DISK, RootDirectory[0]);
            fgetws(input, ARRAYSIZE(input), stdin);
            media = FMIFS_FLOPPY;
            break;

        case DRIVE_FIXED:
        case DRIVE_RAMDISK:
            media = FMIFS_HARDDISK;
            break;
    }

    // Reject attempts to format the system drive
    {
        WCHAR path[MAX_PATH + 1];
        UINT rc;
        rc = GetWindowsDirectoryW(path, MAX_PATH);
        if (rc == 0 || rc > MAX_PATH)
            // TODO: Report "Unable to query system directory"
            return -1;
        if (towlower(path[0]) == towlower(Drive[0]))
        {
            // TODO: report "Cannot format system drive"
            ConResPuts(StdErr, STRING_NO_SUPPORT);
            return -1;
        }
    }

    //
    // Get the existing name and file system, and print out the latter
    //
    if (!GetVolumeInformationW(RootDirectory,
                               volumeName, ARRAYSIZE(volumeName),
                               NULL, NULL, NULL,
                               fileSystem, ARRAYSIZE(fileSystem)))
    {
        dwError = GetLastError();
        if (dwError == ERROR_UNRECOGNIZED_VOLUME)
        {
            // Unformatted volume
            volumeName[0] = UNICODE_NULL;
            wcscpy(fileSystem, L"RAW");
        }
        else
        {
            PrintWin32Error(STRING_NO_VOLUME, dwError);
            return -1;
        }
    }

    /* Display the current file system and the selected one if they differ */
    ConResPrintf(StdOut, STRING_FILESYSTEM, fileSystem);
    if (_wcsicmp(FileSystem, fileSystem) != 0)
        ConResPrintf(StdOut, STRING_NEW_FILESYSTEM, FileSystem);

    /* Verify that the selected file system is supported before continuing */
    {
        DWORD Index = 0;
        BYTE dummy;
        BOOLEAN latestVersion;
        WCHAR szFormatW[MAX_PATH];

        szFormatW[0] = UNICODE_NULL;
        while (QueryAvailableFileSystemFormat(Index++, szFormatW, &dummy, &dummy, &latestVersion))
        {
            if (latestVersion && (_wcsicmp(FileSystem, szFormatW) == 0))
                break;
            szFormatW[0] = UNICODE_NULL;
        }
        if (!szFormatW[0])
        {
            /* The file system is not supported, bail out */
            ConResPrintf(StdErr, STRING_FORMAT_NOT_AVAILABLE, FileSystem);
            return -1;
        }
    }

    if (!QueryDeviceInformation(RootDirectory, &DeviceInformation, sizeof(DeviceInformation)))
    {
        totalNumberOfBytes.QuadPart = 0;
    }
    else
    {
        totalNumberOfBytes.QuadPart = DeviceInformation.SectorSize *
                                      DeviceInformation.SectorCount.QuadPart;
    }

    /* QueryDeviceInformation returns more accurate volume length and works with
     * unformatted volumes, however it will NOT return volume length on XP/2003.
     * Fallback to GetFreeDiskSpaceExW if we did not get any volume length. */
    if (totalNumberOfBytes.QuadPart == 0 &&
        !GetDiskFreeSpaceExW(RootDirectory,
                             NULL,
                             &totalNumberOfBytes,
                             NULL))
    {
        dwError = GetLastError();
        PrintWin32Error(STRING_NO_VOLUME_SIZE, dwError);
        return -1;
    }

    //
    // Make sure they want to do this
    //
    if (driveType == DRIVE_FIXED)
    {
        PCWSTR pszMsg;
        INT Len;

        if (volumeName[0])
        {
            while (TRUE)
            {
                ConResPrintf(StdOut, STRING_LABEL_NAME_EDIT, RootDirectory[0]);
                fgetws(input, ARRAYSIZE(input), stdin);
                input[wcslen(input) - 1] = UNICODE_NULL;

                if (!_wcsicmp(input, volumeName))
                    break;

                ConResPuts(StdOut, STRING_ERROR_LABEL);
            }
        }

        ConResPrintf(StdOut, STRING_YN_FORMAT, RootDirectory[0]);

        Len = LoadStringW(NULL, STRING_YES_NO_FAQ, (PWSTR)&pszMsg, 0);
        if (Len < 2) pszMsg = L"YN";
        while (TRUE)
        {
            fgetws(input, ARRAYSIZE(input), stdin);
            if (towupper(input[0]) == pszMsg[0])
                break;
            if (towupper(input[0]) == pszMsg[1])
            {
                ConPuts(StdOut, L"\n");
                return 0;
            }
        }
    }

    //
    // Tell the user we're doing a long format if appropriate
    //
    if (totalNumberOfBytes.QuadPart > 1024*1024*10)
    {
        _swprintf(szSize, L"%luM\n",
                  (DWORD)(totalNumberOfBytes.QuadPart/(1024*1024)));
    }
    else
    {
        _swprintf(szSize, L"%.2fM\n",
                  ((float)(LONGLONG)totalNumberOfBytes.QuadPart)/(float)(1024.0*1024.0));
    }
    if (QuickFormat)
    {
        ConResPrintf(StdOut, STRING_QUICKFMT, szSize);
        //ConResPuts(StdOut, STRING_CREATE_FSYS); // FIXME: From either FormatEx or the callback.
    }
    else
    {
        // TODO: STRING_FORMATTING if the media type changes (e.g. floppies); STRING_VERIFYING if not.
        ConResPrintf(StdOut, STRING_FORMATTING, szSize);
    }

    //
    // Format away!
    //
    FormatEx(RootDirectory, media, FileSystem, Label, QuickFormat,
             ClusterSize, FormatExCallback);
    if (Error)
        return -1;
    ConPuts(StdOut, L"\n");

    //
    // Enable compression if desired
    //
    if (CompressDrive)
    {
        if (!EnableVolumeCompression(RootDirectory, TRUE))
            ConResPuts(StdOut, STRING_VOL_COMPRESS);
    }

    //
    // Get the label if we don't have it
    //
    if (!GotALabel)
    {
        SIZE_T len;

        if (_wcsicmp(FileSystem, L"FAT")   == 0 ||
            _wcsicmp(FileSystem, L"FAT32") == 0)
        {
            len = 11;
            ConResPuts(StdOut, STRING_ENTER_LABEL_11);
        }
        else
        if (_wcsicmp(FileSystem, L"EXFAT") == 0)
        {
            len = 15; // Windows allows up to 15 characters for EXFAT
            ConResPuts(StdOut, STRING_ENTER_LABEL_15);
        }
        else
        {
            len = MAX_LABEL_LENGTH; // == 32
            ConResPuts(StdOut, STRING_ENTER_LABEL_32);
        }
        fgetws(input, len + 1, stdin);
        // Remove ending LF, if present.
        len = wcslen(input);
        if (len && input[len - 1] == L'\n')
            input[len - 1] = UNICODE_NULL;

        if (!SetVolumeLabelW(RootDirectory, input))
        {
            dwError = GetLastError();
            PrintWin32Error(STRING_NO_LABEL, dwError);
            return -1;
        }
    }

    ConResPuts(StdOut, STRING_FMT_COMPLETE);

    //
    // Get and print out some stuff including the formatted size
    //
    if (!GetDiskFreeSpaceExW(RootDirectory,
                             NULL,
                             &totalNumberOfBytes,
                             &totalNumberOfFreeBytes))
    {
        dwError = GetLastError();
        PrintWin32Error(STRING_NO_VOLUME_SIZE, dwError);
        return -1;
    }

    ConResPrintf(StdOut, STRING_FREE_SPACE, totalNumberOfBytes.QuadPart,
                                            totalNumberOfFreeBytes.QuadPart);

    //
    // Get and print out the new serial number
    //
    if (!GetVolumeInformationW(RootDirectory,
                               NULL, 0,
                               &serialNumber, NULL, NULL,
                               NULL, 0))
    {
        dwError = GetLastError();
        PrintWin32Error(STRING_NO_VOLUME, dwError);
        return -1;
    }

    ConResPrintf(StdOut, STRING_SERIAL_NUMBER,
                         (unsigned int)(serialNumber >> 16),
                         (unsigned int)(serialNumber & 0xFFFF));

    return 0;
}

/* EOF */
