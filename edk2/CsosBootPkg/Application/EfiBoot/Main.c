#include <Uefi.h>
#include <Library/UefiLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/BaseMemoryLib.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/SimpleFileSystem.h>
#include <Protocol/GraphicsOutput.h>
#include <Guid/Acpi.h>
#include "BootGraphics.h"
#include "ElfLoader.h"
#include "SetupUtility.h"
#include "BootConfig.h"

#define CSOS_BOOT_INFO_ADDR 0x40000ULL
#define CSOS_BOOT_INFO_MAGIC 0xC505B007ULL

/* Background #181818, same for RGB and BGR. */
#define CSOS_BG_COLOR 0x00181818U

typedef struct
{
    UINT64 magic;
    UINT64 framebuffer_base;
    UINT32 framebuffer_width;
    UINT32 framebuffer_height;
    UINT32 framebuffer_pixels_per_scanline;
    UINT32 framebuffer_pixel_format; /* EFI_GRAPHICS_PIXEL_FORMAT */

    /* UEFI Memory Map */
    UINT64 memory_map;      /* physical address of EFI_MEMORY_DESCRIPTOR* */
    UINT64 memory_map_size; /* size in bytes */
    UINT64 descriptor_size; /* size of each descriptor */
    UINT32 descriptor_version;

    UINT64 rsdp;

    UINT64 config_addr; /* csos.cfg raw text (EfiLoaderData pages, 0 if absent) */
    UINT64 config_size; /* bytes of csos.cfg (0 if absent) */

    UINT32 framebuffer_phys_w_mm; /* panel physical width, mm (EDID; 0=unknown) */
    UINT32 framebuffer_phys_h_mm; /* panel physical height, mm (EDID; 0=unknown) */
} BootInfo;

typedef VOID (*KERNEL_ENTRY)(BootInfo *);

static EFI_STATUS
FindAcpiRsdp(
    OUT UINT64 *Rsdp)
{
    EFI_STATUS Status;
    VOID *Table;

    *Rsdp = 0;

    Status = EfiGetSystemConfigurationTable(&gEfiAcpiTableGuid, &Table);
    if (EFI_ERROR(Status))
    {
        Status = EfiGetSystemConfigurationTable(&gEfiAcpi10TableGuid, &Table);
    }

    if (EFI_ERROR(Status) || (Table == NULL))
    {
        return EFI_NOT_FOUND;
    }

    *Rsdp = (UINT64)(UINTN)Table;
    return EFI_SUCCESS;
}

static EFI_STATUS
InitGraphics(
    OUT BootInfo *Info)
{
    EFI_GRAPHICS_OUTPUT_PROTOCOL *Gop;
    EFI_STATUS Status;

    Status = gBS->LocateProtocol(
        &gEfiGraphicsOutputProtocolGuid,
        NULL,
        (VOID **)&Gop);
    if (EFI_ERROR(Status))
    {
        Print(L"\x1B[31m[FAILURE]\x1B[0m EFIBOOT: Locate GOP failed: %r\n", Status);
        return Status;
    }

    if ((Gop->Mode == NULL) || (Gop->Mode->Info == NULL))
    {
        Print(L"\x1B[31m[FAILURE]\x1B[0m EFIBOOT: GOP mode info unavailable\n");
        return EFI_UNSUPPORTED;
    }

    Info->framebuffer_base = Gop->Mode->FrameBufferBase;
    Info->framebuffer_width = Gop->Mode->Info->HorizontalResolution;
    Info->framebuffer_height = Gop->Mode->Info->VerticalResolution;
    Info->framebuffer_pixels_per_scanline = Gop->Mode->Info->PixelsPerScanLine;
    Info->framebuffer_pixel_format = (UINT32)Gop->Mode->Info->PixelFormat;

    if (Gop->Mode->Info->PixelFormat == PixelBltOnly)
    {
        return EFI_UNSUPPORTED;
    }


    /* Setup Utility already drew the UI; only record BootInfo here. */
    /* Writing stride*height pixels can exceed FrameBufferSize and corrupt UEFI memory. */


    return EFI_SUCCESS;
}

EFI_STATUS
EFIAPI
UefiMain(
    IN EFI_HANDLE ImageHandle,
    IN EFI_SYSTEM_TABLE *SystemTable)
{
    EFI_LOADED_IMAGE_PROTOCOL *LoadedImage;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs;
    EFI_FILE_PROTOCOL *Root;
    EFI_STATUS Status;
    EFI_PHYSICAL_ADDRESS EntryPoint;
    EFI_PHYSICAL_ADDRESS KernelBase;
    EFI_PHYSICAL_ADDRESS BootInfoPhys;
    UINTN MapKey;
    EFI_MEMORY_DESCRIPTOR *MemMap;
    UINTN MemMapSize;
    UINTN DescriptorSize;
    UINT32 DescriptorVersion;
    UINTN Retry;
    BootInfo *BootInfoPtr;
    CSOS_BOOT_SETUP SetupConfig;
    BOOLEAN EnterSetup;
    BOOLEAN BootRequested;
    BOOLEAN SetupInitialized;
    EFI_PHYSICAL_ADDRESS CfgAddr;
    UINTN CfgSize;

    (VOID) SystemTable;

    ZeroMem(&SetupConfig, sizeof(SetupConfig));

    SetupInitialized = FALSE;
    Status = CsosSetupUtilityInit(ImageHandle);
    if (!EFI_ERROR(Status))
    {
        SetupInitialized = TRUE;
        CsosSetupUtilityGetConfig(&SetupConfig);
    }
    else
    {
        Print(L"\x1B[31m[FAILURE]\x1B[0m EFIBOOT: Setup Utility init failed: %r (continue without GUI)\n", Status);
    }

    Status = BootGraphicsApplyMode(&SetupConfig);
    if (EFI_ERROR(Status))
    {
        Print(L"\x1B[31m[FAILURE]\x1B[0m EFIBOOT: graphics mode setup failed: %r\n", Status);
    }

    if (SetupInitialized)
    {
        Status = CsosSetupUtilityBeginUi();
        if (EFI_ERROR(Status))
        {
            Print(L"\x1B[31m[FAILURE]\x1B[0m EFIBOOT: Setup Utility UI unavailable: %r (continue without GUI)\n", Status);
            SetupInitialized = FALSE;
        }
        else
        {
            EnterSetup = FALSE;
            BootRequested = FALSE;
            if (SetupConfig.AutoBoot != 0)
            {
                CsosSetupUtilityWaitForKey(SetupConfig.BootTimeout, &EnterSetup);
            }
            else
            {
                EnterSetup = TRUE;
            }

            while (EnterSetup && !BootRequested)
            {
                Status = CsosSetupUtilityRun(&BootRequested);
                if (EFI_ERROR(Status))
                {
                    Print(L"\x1B[31m[FAILURE]\x1B[0m EFIBOOT: Setup Utility failed: %r\n", Status);
                    break;
                }

                if (!BootRequested)
                {
                    CsosSetupUtilityWaitForKey(SetupConfig.BootTimeout, &EnterSetup);
                }
            }

            CsosSetupUtilityGetConfig(&SetupConfig);
            BootGraphicsApplyMode(&SetupConfig);
        }
    }

    Status = gBS->HandleProtocol(
        ImageHandle,
        &gEfiLoadedImageProtocolGuid,
        (VOID **)&LoadedImage);
    if (EFI_ERROR(Status))
    {
        CsosShowFatalError(L"GET LOADED IMAGE PROTOCOL", Status);
        return Status;
    }

    Status = gBS->HandleProtocol(
        LoadedImage->DeviceHandle,
        &gEfiSimpleFileSystemProtocolGuid,
        (VOID **)&Fs);
    if (EFI_ERROR(Status))
    {
        CsosShowFatalError(L"GET ESP FILESYSTEM", Status);
        return Status;
    }

    Status = Fs->OpenVolume(Fs, &Root);
    if (EFI_ERROR(Status))
    {
        CsosShowFatalError(L"OPEN ESP VOLUME", Status);
        return Status;
    }

    /* grub.cfg-style config: load and keep raw text for the kernel. */
    /* Missing file is fine: CfgAddr/CfgSize stay 0, kernel uses defaults. */
    CfgAddr = 0;
    CfgSize = 0;
    {
        EFI_STATUS CfgStatus = LoadBootConfig(Root, L"\\csos.cfg", &CfgAddr, &CfgSize);
        if (EFI_ERROR(CfgStatus) && CfgStatus != EFI_NOT_FOUND)
        {
            Print(L"\x1B[31m[FAILURE]\x1B[0m EFIBOOT: csos.cfg load error: %r (continue with defaults)\n", CfgStatus);
            CfgAddr = 0;
            CfgSize = 0;
        }
    }

    Status = LoadElf64(Root, L"\\kernel.elf", &EntryPoint, &KernelBase);
    if (EFI_ERROR(Status))
    {
        CsosShowFatalError(L"LOAD KERNEL.ELF", Status);
        return Status;
    }

    (VOID) KernelBase;

    BootInfoPhys = CSOS_BOOT_INFO_ADDR;
    Status = gBS->AllocatePages(
        AllocateAddress,
        EfiLoaderData,
        1,
        &BootInfoPhys);
    if (EFI_ERROR(Status))
    {
        CsosShowFatalError(L"ALLOCATE BOOT INFO PAGE", Status);
        return Status;
    }

    BootInfoPtr = (BootInfo *)(UINTN)BootInfoPhys;
    ZeroMem(BootInfoPtr, sizeof(BootInfo));
    BootInfoPtr->magic = CSOS_BOOT_INFO_MAGIC;
    BootInfoPtr->config_addr = (UINT64)CfgAddr;
    BootInfoPtr->config_size = (UINT64)CfgSize;

    Status = FindAcpiRsdp(&BootInfoPtr->rsdp);
    if (EFI_ERROR(Status))
    {
        Print(L"\x1B[31m[FAILURE]\x1B[0m EFIBOOT: ACPI RSDP not found: %r\n", Status);
        BootInfoPtr->rsdp = 0;
    }

    Status = InitGraphics(BootInfoPtr);
    if (EFI_ERROR(Status))
    {
        Print(L"\x1B[31m[FAILURE]\x1B[0m EFIBOOT: InitGraphics failed: %r (continue without FB)\n", Status);
        BootInfoPtr->framebuffer_base = 0;
    }

    BootInfoPtr->framebuffer_phys_w_mm = 0;
    BootInfoPtr->framebuffer_phys_h_mm = 0;
    {
        UINT32 PhysW = 0;
        UINT32 PhysH = 0;

        if (!EFI_ERROR(BootGraphicsEdidPhysicalSize(&PhysW, &PhysH)))
        {
            BootInfoPtr->framebuffer_phys_w_mm = PhysW;
            BootInfoPtr->framebuffer_phys_h_mm = PhysH;
        }
    }

    if (SetupInitialized)
    {
        CsosSetupUtilityFree();
        SetupInitialized = FALSE;
    }

    for (Retry = 0; Retry < 5; Retry++)
    {
        MemMap = NULL;
        MemMapSize = 0;
        Status = gBS->GetMemoryMap(
            &MemMapSize,
            MemMap,
            &MapKey,
            &DescriptorSize,
            &DescriptorVersion);
        if (Status != EFI_BUFFER_TOO_SMALL)
        {
            CsosShowFatalError(L"READ MEMORY MAP", Status);
            return Status;
        }

        MemMapSize += SIZE_4KB;
        MemMap = AllocatePool(MemMapSize);
        if (MemMap == NULL)
        {
            CsosShowFatalError(L"READ MEMORY MAP", EFI_OUT_OF_RESOURCES);
            return EFI_OUT_OF_RESOURCES;
        }

        Status = gBS->GetMemoryMap(
            &MemMapSize,
            MemMap,
            &MapKey,
            &DescriptorSize,
            &DescriptorVersion);
        if (EFI_ERROR(Status))
        {
            FreePool(MemMap);
            CsosShowFatalError(L"READ MEMORY MAP", Status);
            return Status;
        }

        BootInfoPtr->memory_map = (UINT64)(UINTN)MemMap;
        BootInfoPtr->memory_map_size = (UINT64)MemMapSize;
        BootInfoPtr->descriptor_size = (UINT64)DescriptorSize;
        BootInfoPtr->descriptor_version = DescriptorVersion;

        Status = gBS->ExitBootServices(ImageHandle, MapKey);
        if (!EFI_ERROR(Status))
        {
            break;
        }

        FreePool(MemMap);
    }

    if (EFI_ERROR(Status))
    {
        CsosShowFatalError(L"EXIT BOOT SERVICES", Status);
        return Status;
    }

    ((KERNEL_ENTRY)(UINTN)EntryPoint)(BootInfoPtr);

    return EFI_SUCCESS;
}
