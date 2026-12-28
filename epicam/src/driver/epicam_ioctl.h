// SPDX-License-Identifier: MIT
//
// Interface of EpiCam.sys. Include <ntddk.h> or <windows.h> and <winioctl.h> first.
#pragma once
#include "../core/epicam_types.h"

#define EPICAM_DEVICE_NAME  L"\\Device\\EpiCam"
#define EPICAM_LINK_NAME    L"\\DosDevices\\EpiCam"
#define EPICAM_USER_PATH    L"\\\\.\\EpiCam"

#define EPICAM_IOCTL(n) CTL_CODE(0x8000u, 0x800 + (n), METHOD_BUFFERED, FILE_READ_ACCESS | FILE_WRITE_ACCESS)
#define IOCTL_EPICAM_DIAG           EPICAM_IOCTL(0)     // in: struct epc_diag_request, out: struct epc_diag. Every page is mapped read-only.
#define IOCTL_EPICAM_CLOCK_CHECK    EPICAM_IOCTL(1)     // out: struct epc_clock_report
#define IOCTL_EPICAM_PROBE          EPICAM_IOCTL(2)     // in: struct epc_probe_request, out: struct epc_probe_report
#define IOCTL_EPICAM_RECEIVER_CHECK EPICAM_IOCTL(3)     // in: struct epc_receiver_request, out: struct epc_receiver_report
// also dma-dry and arm-dry. in: struct epc_capture_request, out: struct epc_receiver_report, at EPC_CAPTURE_HEADER the frame in a room of
// epc_output_frame bytes, and behind that EPC_NV12_BYTES of picture for a ring
#define IOCTL_EPICAM_CAPTURE        CTL_CODE(0x8000u, 0x804, METHOD_OUT_DIRECT, FILE_READ_ACCESS | FILE_WRITE_ACCESS)
#define IOCTL_EPICAM_TBU_CHECK      EPICAM_IOCTL(5)     // out: struct epc_tbu_report
#define IOCTL_EPICAM_MMU_CHECK      EPICAM_IOCTL(6)     // in: struct epc_mmu_request, out: struct epc_mmu_report
#define IOCTL_EPICAM_AF_CAL         EPICAM_IOCTL(7)     // epc_receiver_request -> epc_af_report
// A request that ran succeeds, also if the hardware did not do what it should: see Result in the report.
