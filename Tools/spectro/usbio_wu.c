
/* General USB I/O support for MSWin using native Windows WinUSB (winusb.dll + SetupAPI). */
/* This file is conditionally #included into usbio.c when EN_WINUSB is defined. */

/*
 * Native WinUSB backend for ArgyllCMS spectro on Windows 10/11.
 *
 * Supports instruments bound to Microsoft's inbox winusb.inf driver via MS OS
 * descriptors (USB\MS_COMP_WINUSB, e.g. Datacolor Spyder 2024 / SpyderPro
 * GUID {3C5E1462-5695-4E18-876B-F3F3D08AAF18}), ArgyllCMS DeviceGUID
 * {247E32A0-32F9-11DF-AACC-0002A5D5C51B}, GUID_DEVINTERFACE_USB_DEVICE, or
 * custom Zadig DeviceInterfaceGUIDs without replacing system drivers.
 *
 * This material is licenced under the GNU GENERAL PUBLIC LICENSE Version 2 or later :-
 * see the License2.txt file for licencing details.
 */

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <ctype.h>
#include <windows.h>
#include <winioctl.h>
#include <setupapi.h>

#pragma comment(lib, "setupapi.lib")
#pragma comment(lib, "advapi32.lib")

#define WU_DEFAULT_TIMEOUT 5000
#define WU_PIPE_TRANSFER_TIMEOUT 0x03
#define WU_ALLOW_PARTIAL_READS   0x05

#pragma pack(push, 1)
typedef struct _WU_WINUSB_SETUP_PACKET {
	UCHAR   RequestType;
	UCHAR   Request;
	USHORT  Value;
	USHORT  Index;
	USHORT  Length;
} WU_WINUSB_SETUP_PACKET;
#pragma pack(pop)

typedef BOOL (__stdcall *pfn_WinUsb_Initialize_t)(HANDLE DeviceHandle, PVOID *InterfaceHandle);
typedef BOOL (__stdcall *pfn_WinUsb_Free_t)(PVOID InterfaceHandle);
typedef BOOL (__stdcall *pfn_WinUsb_GetAssociatedInterface_t)(PVOID InterfaceHandle, UCHAR AssociatedInterfaceIndex, PVOID *AssociatedInterfaceHandle);
typedef BOOL (__stdcall *pfn_WinUsb_GetDescriptor_t)(PVOID InterfaceHandle, UCHAR DescriptorType, UCHAR Index, USHORT LanguageID, PUCHAR Buffer, ULONG BufferLength, PULONG LengthTransferred);
typedef BOOL (__stdcall *pfn_WinUsb_SetCurrentAlternateSetting_t)(PVOID InterfaceHandle, UCHAR SettingNumber);
typedef BOOL (__stdcall *pfn_WinUsb_GetCurrentAlternateSetting_t)(PVOID InterfaceHandle, PUCHAR SettingNumber);
typedef BOOL (__stdcall *pfn_WinUsb_SetPipePolicy_t)(PVOID InterfaceHandle, UCHAR PipeID, ULONG PolicyType, ULONG ValueLength, PVOID Value);
typedef BOOL (__stdcall *pfn_WinUsb_ReadPipe_t)(PVOID InterfaceHandle, UCHAR PipeID, PUCHAR Buffer, ULONG BufferLength, PULONG LengthTransferred, LPOVERLAPPED Overlapped);
typedef BOOL (__stdcall *pfn_WinUsb_WritePipe_t)(PVOID InterfaceHandle, UCHAR PipeID, PUCHAR Buffer, ULONG BufferLength, PULONG LengthTransferred, LPOVERLAPPED Overlapped);
typedef BOOL (__stdcall *pfn_WinUsb_ControlTransfer_t)(PVOID InterfaceHandle, WU_WINUSB_SETUP_PACKET SetupPacket, PUCHAR Buffer, ULONG BufferLength, PULONG LengthTransferred, LPOVERLAPPED Overlapped);
typedef BOOL (__stdcall *pfn_WinUsb_ResetPipe_t)(PVOID InterfaceHandle, UCHAR PipeID);
typedef BOOL (__stdcall *pfn_WinUsb_AbortPipe_t)(PVOID InterfaceHandle, UCHAR PipeID);
typedef BOOL (__stdcall *pfn_WinUsb_FlushPipe_t)(PVOID InterfaceHandle, UCHAR PipeID);
typedef BOOL (__stdcall *pfn_WinUsb_GetOverlappedResult_t)(PVOID InterfaceHandle, LPOVERLAPPED lpOverlapped, LPDWORD lpNumberOfBytesTransferred, BOOL bWait);
typedef BOOL (__stdcall *pfn_CancelIoEx_t)(HANDLE hFile, LPOVERLAPPED lpOverlapped);

static volatile LONG g_winusb_state = 0; /* 0 = uninit, 1 = initing, 2 = ready, -1 = unavailable */
static pfn_WinUsb_Initialize_t                 pWinUsb_Initialize = NULL;
static pfn_WinUsb_Free_t                       pWinUsb_Free = NULL;
static pfn_WinUsb_GetAssociatedInterface_t     pWinUsb_GetAssociatedInterface = NULL;
static pfn_WinUsb_GetDescriptor_t              pWinUsb_GetDescriptor = NULL;
static pfn_WinUsb_SetCurrentAlternateSetting_t pWinUsb_SetCurrentAlternateSetting = NULL;
static pfn_WinUsb_GetCurrentAlternateSetting_t pWinUsb_GetCurrentAlternateSetting = NULL;
static pfn_WinUsb_SetPipePolicy_t              pWinUsb_SetPipePolicy = NULL;
static pfn_WinUsb_ReadPipe_t                   pWinUsb_ReadPipe = NULL;
static pfn_WinUsb_WritePipe_t                  pWinUsb_WritePipe = NULL;
static pfn_WinUsb_ControlTransfer_t            pWinUsb_ControlTransfer = NULL;
static pfn_WinUsb_ResetPipe_t                  pWinUsb_ResetPipe = NULL;
static pfn_WinUsb_AbortPipe_t                  pWinUsb_AbortPipe = NULL;
static pfn_WinUsb_FlushPipe_t                  pWinUsb_FlushPipe = NULL;
static pfn_WinUsb_GetOverlappedResult_t        pWinUsb_GetOverlappedResult = NULL;
static pfn_CancelIoEx_t                        pCancelIoEx = NULL;

typedef struct {
	PVOID iface_handle;
	HANDLE dev_handle;
	LPOVERLAPPED olap;
	unsigned char endpoint;
} wu_cancel_ctx;

static int icoms_usb_control_msg_wu(icoms *p, int *transferred, int requesttype, int request,
                          int value, int index, unsigned char *bytes, int size, int timeout);

static int init_winusb(void) {
	LONG st = InterlockedCompareExchange(&g_winusb_state, 1, 0);
	if (st == 2)
		return 1;
	if (st == -1)
		return 0;
	if (st == 1) {
		while (g_winusb_state == 1)
			Sleep(1);
		return (g_winusb_state == 2) ? 1 : 0;
	}

	{
		HMODULE hWinUsb = LoadLibraryA("winusb.dll");
		HMODULE hKernel = GetModuleHandleA("kernel32.dll");
		if (hKernel != NULL) {
			pCancelIoEx = (pfn_CancelIoEx_t)GetProcAddress(hKernel, "CancelIoEx");
		}
		if (hWinUsb == NULL) {
			InterlockedExchange(&g_winusb_state, -1);
			return 0;
		}
		pWinUsb_Initialize                 = (pfn_WinUsb_Initialize_t)GetProcAddress(hWinUsb, "WinUsb_Initialize");
		pWinUsb_Free                       = (pfn_WinUsb_Free_t)GetProcAddress(hWinUsb, "WinUsb_Free");
		pWinUsb_GetAssociatedInterface     = (pfn_WinUsb_GetAssociatedInterface_t)GetProcAddress(hWinUsb, "WinUsb_GetAssociatedInterface");
		pWinUsb_GetDescriptor              = (pfn_WinUsb_GetDescriptor_t)GetProcAddress(hWinUsb, "WinUsb_GetDescriptor");
		pWinUsb_SetCurrentAlternateSetting = (pfn_WinUsb_SetCurrentAlternateSetting_t)GetProcAddress(hWinUsb, "WinUsb_SetCurrentAlternateSetting");
		pWinUsb_GetCurrentAlternateSetting = (pfn_WinUsb_GetCurrentAlternateSetting_t)GetProcAddress(hWinUsb, "WinUsb_GetCurrentAlternateSetting");
		pWinUsb_SetPipePolicy              = (pfn_WinUsb_SetPipePolicy_t)GetProcAddress(hWinUsb, "WinUsb_SetPipePolicy");
		pWinUsb_ReadPipe                   = (pfn_WinUsb_ReadPipe_t)GetProcAddress(hWinUsb, "WinUsb_ReadPipe");
		pWinUsb_WritePipe                  = (pfn_WinUsb_WritePipe_t)GetProcAddress(hWinUsb, "WinUsb_WritePipe");
		pWinUsb_ControlTransfer            = (pfn_WinUsb_ControlTransfer_t)GetProcAddress(hWinUsb, "WinUsb_ControlTransfer");
		pWinUsb_ResetPipe                  = (pfn_WinUsb_ResetPipe_t)GetProcAddress(hWinUsb, "WinUsb_ResetPipe");
		pWinUsb_AbortPipe                  = (pfn_WinUsb_AbortPipe_t)GetProcAddress(hWinUsb, "WinUsb_AbortPipe");
		pWinUsb_FlushPipe                  = (pfn_WinUsb_FlushPipe_t)GetProcAddress(hWinUsb, "WinUsb_FlushPipe");
		pWinUsb_GetOverlappedResult        = (pfn_WinUsb_GetOverlappedResult_t)GetProcAddress(hWinUsb, "WinUsb_GetOverlappedResult");

		if (pWinUsb_Initialize == NULL
		 || pWinUsb_Free == NULL
		 || pWinUsb_GetDescriptor == NULL
		 || pWinUsb_SetPipePolicy == NULL
		 || pWinUsb_ReadPipe == NULL
		 || pWinUsb_WritePipe == NULL
		 || pWinUsb_ControlTransfer == NULL
		 || pWinUsb_ResetPipe == NULL
		 || pWinUsb_AbortPipe == NULL
		 || pWinUsb_GetOverlappedResult == NULL) {
			InterlockedExchange(&g_winusb_state, -1);
			return 0;
		}
		InterlockedExchange(&g_winusb_state, 2);
		return 1;
	}
}

/* Known DeviceInterfaceGUIDs used by colorimeters under Windows WinUSB:
 * 1) Datacolor MS OS WinUSB GUID: {3C5E1462-5695-4E18-876B-F3F3D08AAF18}
 * 2) ArgyllCMS DeviceGUID:        {247E32A0-32F9-11DF-AACC-0002A5D5C51B}
 * 3) GUID_DEVINTERFACE_USB_DEVICE:{A5DCBF10-6530-11D2-901F-00C04FB951ED}
 */
static const GUID g_known_winusb_guids[] = {
	{ 0x3c5e1462, 0x5695, 0x4e18, { 0x87, 0x6b, 0xf3, 0xf3, 0xd0, 0x8a, 0xaf, 0x18 } },
	{ 0x247e32a0, 0x32f9, 0x11df, { 0xaa, 0xcc, 0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b } },
	{ 0xa5dcbf10, 0x6530, 0x11d2, { 0x90, 0x1f, 0x00, 0xc0, 0x4f, 0xb9, 0x51, 0xed } }
};

/* Parse hex VID_xxxx and PID_yyyy case-insensitively from a DevicePath or HardwareID */
static int wu_parse_vid_pid_str(const char *s, unsigned int *pvid, unsigned int *ppid) {
	int got_vid = 0, got_pid = 0;
	const char *p;
	if (s == NULL)
		return 0;
	for (p = s; *p != '\0'; p++) {
		if (!got_vid
		 && (p[0] == 'v' || p[0] == 'V')
		 && (p[1] == 'i' || p[1] == 'I')
		 && (p[2] == 'd' || p[2] == 'D')
		 && p[3] == '_'
		 && isxdigit((unsigned char)p[4])
		 && isxdigit((unsigned char)p[5])
		 && isxdigit((unsigned char)p[6])
		 && isxdigit((unsigned char)p[7])) {
			char hex[5];
			memcpy(hex, p + 4, 4);
			hex[4] = '\0';
			*pvid = (unsigned int)strtoul(hex, NULL, 16);
			got_vid = 1;
		} else if (!got_pid
		 && (p[0] == 'p' || p[0] == 'P')
		 && (p[1] == 'i' || p[1] == 'I')
		 && (p[2] == 'd' || p[2] == 'D')
		 && p[3] == '_'
		 && isxdigit((unsigned char)p[4])
		 && isxdigit((unsigned char)p[5])
		 && isxdigit((unsigned char)p[6])
		 && isxdigit((unsigned char)p[7])) {
			char hex[5];
			memcpy(hex, p + 4, 4);
			hex[4] = '\0';
			*ppid = (unsigned int)strtoul(hex, NULL, 16);
			got_pid = 1;
		}
		if (got_vid && got_pid)
			return 1;
	}
	return 0;
}

/* Parse "{XXXXXXXX-XXXX-XXXX-XXXX-XXXXXXXXXXXX}" into a GUID */
static int wu_parse_guid_string(const char *s, GUID *out_guid) {
	unsigned long d1;
	unsigned int d2, d3, b[8];
	int n;
	if (s == NULL || out_guid == NULL)
		return 0;
	while (*s != '\0' && *s != '{')
		s++;
	if (*s != '{')
		return 0;
	n = sscanf(s, "{%8lx-%4x-%4x-%2x%2x-%2x%2x%2x%2x%2x%2x}",
	           &d1, &d2, &d3, &b[0], &b[1], &b[2], &b[3], &b[4], &b[5], &b[6], &b[7]);
	if (n != 11)
		return 0;
	out_guid->Data1 = d1;
	out_guid->Data2 = (USHORT)d2;
	out_guid->Data3 = (USHORT)d3;
	for (n = 0; n < 8; n++)
		out_guid->Data4[n] = (BYTE)b[n];
	return 1;
}

typedef struct {
	DWORD devinsts[256];
	int n_devinsts;
} wu_enum_dedup;

static int wu_is_devinst_seen(const wu_enum_dedup *dd, DWORD devinst) {
	int i;
	for (i = 0; i < dd->n_devinsts; i++) {
		if (dd->devinsts[i] == devinst)
			return 1;
	}
	return 0;
}

static void wu_mark_devinst_seen(wu_enum_dedup *dd, DWORD devinst) {
	if (dd->n_devinsts < 256 && !wu_is_devinst_seen(dd, devinst))
		dd->devinsts[dd->n_devinsts++] = devinst;
}

/* Enumerate all present WinUSB device interfaces matching a specific GUID */
static int wu_enum_for_guid(icompaths *p, int upto, const GUID *guid, wu_enum_dedup *dd) {
	HDEVINFO hDevInfo;
	DWORD idx;

	hDevInfo = SetupDiGetClassDevsA(guid, NULL, NULL, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
	if (hDevInfo == INVALID_HANDLE_VALUE)
		return ICOM_OK;

	for (idx = 0; ; idx++) {
		SP_DEVICE_INTERFACE_DATA ifData;
		SP_DEVINFO_DATA devInfo;
		DWORD reqSize = 0;
		PSP_DEVICE_INTERFACE_DETAIL_DATA_A detail = NULL;
		unsigned int vid = 0, pid = 0, nep10 = 0xffff;
		unsigned int configix, nconfig;
		devType itype;
		HANDLE hDev = INVALID_HANDLE_VALUE;
		PVOID hWinUsb = NULL;
		unsigned char buf[IUSB_DESC_TYPE_DEVICE_SIZE];
		ULONG xferred = 0;
		struct usb_idevice *usbd = NULL;
		int rv;

		memset(&ifData, 0, sizeof(ifData));
		ifData.cbSize = sizeof(SP_DEVICE_INTERFACE_DATA);
		if (!SetupDiEnumDeviceInterfaces(hDevInfo, NULL, guid, idx, &ifData))
			break;

		SetupDiGetDeviceInterfaceDetailA(hDevInfo, &ifData, NULL, 0, &reqSize, NULL);
		if (reqSize == 0 || reqSize > 4096)
			continue;

		detail = (PSP_DEVICE_INTERFACE_DETAIL_DATA_A)calloc(1, reqSize);
		if (detail == NULL)
			continue;
		detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_A);

		memset(&devInfo, 0, sizeof(devInfo));
		devInfo.cbSize = sizeof(SP_DEVINFO_DATA);

		if (!SetupDiGetDeviceInterfaceDetailA(hDevInfo, &ifData, detail, reqSize, NULL, &devInfo)) {
			free(detail);
			continue;
		}

		/* Deduplicate by DevInst if already added on an earlier GUID pass */
		if (wu_is_devinst_seen(dd, devInfo.DevInst)) {
			free(detail);
			continue;
		}

		/* Filter by VID/PID BEFORE opening any Win32 handle so non-instrument USB devices are untouched */
		if (!wu_parse_vid_pid_str(detail->DevicePath, &vid, &pid)) {
			char hwid[1024];
			memset(hwid, 0, sizeof(hwid));
			if (SetupDiGetDeviceRegistryPropertyA(hDevInfo, &devInfo, SPDRP_HARDWAREID,
			                                      NULL, (PBYTE)hwid, sizeof(hwid) - 2, NULL)) {
				const char *hp = hwid;
				while (*hp != '\0') {
					if (wu_parse_vid_pid_str(hp, &vid, &pid))
						break;
					hp += strlen(hp) + 1;
				}
			}
		}

		if ((vid == 0 && pid == 0) || (itype = inst_usb_match(vid, pid, 0)) == instUnknown) {
			free(detail);
			continue;
		}

		if (p->check_usb_upto(p, upto, itype)) {
			a1logd(p->log, 6, "usb_get_paths_wu: skipping vid 0x%04x pid 0x%04x (already claimed by prior driver)\n", vid, pid);
			free(detail);
			continue;
		}

		a1logd(p->log, 6, "usb_get_paths_wu: probing recognized instrument vid 0x%04x pid 0x%04x path '%s'\n",
		       vid, pid, detail->DevicePath);

		hDev = CreateFileA(detail->DevicePath,
		                   GENERIC_READ | GENERIC_WRITE,
		                   FILE_SHARE_READ | FILE_SHARE_WRITE,
		                   NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
		if (hDev == INVALID_HANDLE_VALUE) {
			a1logd(p->log, 6, "usb_get_paths_wu: CreateFile failed (%lu) on '%s'\n",
			       GetLastError(), detail->DevicePath);
			free(detail);
			continue;
		}

		if (!pWinUsb_Initialize(hDev, &hWinUsb)) {
			a1logd(p->log, 6, "usb_get_paths_wu: WinUsb_Initialize failed (%lu) on '%s'\n",
			       GetLastError(), detail->DevicePath);
			CloseHandle(hDev);
			free(detail);
			continue;
		}

		/* Read USB_DEVICE_DESCRIPTOR (0x01) */
		xferred = 0;
		if (!pWinUsb_GetDescriptor(hWinUsb, IUSB_DESC_TYPE_DEVICE, 0, 0,
		                           buf, IUSB_DESC_TYPE_DEVICE_SIZE, &xferred)
		 || xferred < IUSB_DESC_TYPE_DEVICE_SIZE) {
			a1logd(p->log, 1, "usb_get_paths_wu: failed to read device descriptor '%s'\n", detail->DevicePath);
			pWinUsb_Free(hWinUsb);
			CloseHandle(hDev);
			free(detail);
			continue;
		}

		vid = usb2ushort(buf + 8);
		pid = usb2ushort(buf + 10);
		nconfig = buf[17];

		if ((itype = inst_usb_match(vid, pid, 0)) == instUnknown) {
			pWinUsb_Free(hWinUsb);
			CloseHandle(hDev);
			free(detail);
			continue;
		}

		usbd = (struct usb_idevice *)calloc(sizeof(struct usb_idevice), 1);
		if (usbd == NULL) {
			a1loge(p->log, ICOM_SYS, "usb_get_paths_wu: calloc failed!\n");
			pWinUsb_Free(hWinUsb);
			CloseHandle(hDev);
			free(detail);
			SetupDiDestroyDeviceInfoList(hDevInfo);
			return ICOM_SYS;
		}

		usbd->is_wu = 1;
		usbd->iserialno = buf[16];
		usbd->nconfig = nconfig;
		usbd->handle = INVALID_HANDLE_VALUE;

		for (configix = 0; configix < nconfig; configix++) {
			unsigned char hdr[IUSB_DESC_TYPE_CONFIG_SIZE];
			unsigned char *buf2 = NULL, *bp, *zp;
			int configno, totlen;
			unsigned int ninfaces, nep;
			int ifaceno = 0;

			xferred = 0;
			if (!pWinUsb_GetDescriptor(hWinUsb, IUSB_DESC_TYPE_CONFIG, (UCHAR)configix, 0,
			                           hdr, IUSB_DESC_TYPE_CONFIG_SIZE, &xferred)
			 || xferred < IUSB_DESC_TYPE_CONFIG_SIZE) {
				a1logd(p->log, 1, "usb_get_paths_wu: failed to read configix %u header\n", configix);
				break;
			}

			configno = hdr[5];
			if (configno != 1)
				continue;

			totlen = usb2ushort(hdr + 2);
			if (totlen < IUSB_DESC_TYPE_CONFIG_SIZE) {
				a1logd(p->log, 1, "usb_get_paths_wu: strange config totlen %d\n", totlen);
				break;
			}

			buf2 = (unsigned char *)calloc(1, totlen);
			if (buf2 == NULL) {
				free(usbd);
				pWinUsb_Free(hWinUsb);
				CloseHandle(hDev);
				free(detail);
				SetupDiDestroyDeviceInfoList(hDevInfo);
				return ICOM_SYS;
			}

			xferred = 0;
			if (!pWinUsb_GetDescriptor(hWinUsb, IUSB_DESC_TYPE_CONFIG, (UCHAR)configix, 0,
			                           buf2, (ULONG)totlen, &xferred)
			 || (int)xferred < totlen) {
				a1logd(p->log, 1, "usb_get_paths_wu: failed to read full config descriptor (%lu/%d)\n",
				       xferred, totlen);
				free(buf2);
				break;
			}

			bp = buf2 + buf2[0];
			zp = buf2 + totlen;
			ninfaces = 0;
			nep = 0;
			usbd->nifce = buf2[4];
			usbd->config = configno = buf2[5];

			for (; bp < zp && bp[0] > 0; bp += bp[0]) {
				if ((bp + 1) >= zp)
					break;
				if (bp[1] == IUSB_DESC_TYPE_INTERFACE) {
					ninfaces++;
					if ((bp + 2) >= zp)
						break;
					ifaceno = bp[2];
				} else if (bp[1] == IUSB_DESC_TYPE_ENDPOINT) {
					nep++;
					if ((bp + 5) >= zp)
						break;
					if (configno == 1) {
						int ad = bp[2];
						nep10 = nep;
						usbd->EPINFO(ad).valid = 1;
						usbd->EPINFO(ad).addr = ad;
						usbd->EPINFO(ad).packetsize = usb2ushort(bp + 4);
						usbd->EPINFO(ad).type = bp[3] & IUSB_ENDPOINT_TYPE_MASK;
						usbd->EPINFO(ad).ifaceno = ifaceno;
						a1logd(p->log, 6, "WinUSB set ep ad 0x%x packetsize %d type %d iface %d\n",
						       ad, usbd->EPINFO(ad).packetsize, usbd->EPINFO(ad).type, ifaceno);
					}
				}
			}
			free(buf2);
			break;
		}

		pWinUsb_Free(hWinUsb);
		CloseHandle(hDev);

		if (nep10 == 0xffff) {
			a1logd(p->log, 1, "usb_get_paths_wu: failed to find endpoints for '%s'\n", detail->DevicePath);
			free(usbd);
			free(detail);
			continue;
		}

		if ((itype = inst_usb_match(vid, pid, nep10)) != instUnknown
		 && !p->check_usb_upto(p, upto, itype)) {
			char pname[400];
			a1logd(p->log, 1, "usb_get_paths_wu: found instrument vid 0x%04x, pid 0x%04x (%s)\n",
			       vid, pid, inst_name(itype));

			_snprintf(pname, sizeof(pname) - 1, "winusb:%04x:%04x (%s)", vid, pid, inst_name(itype));
			pname[sizeof(pname) - 1] = '\0';

			if ((usbd->dpath = _strdup(detail->DevicePath)) == NULL) {
				free(usbd);
				free(detail);
				SetupDiDestroyDeviceInfoList(hDevInfo);
				return ICOM_SYS;
			}

			wu_mark_devinst_seen(dd, devInfo.DevInst);
			free(detail);

			if ((rv = p->add_usb(p, pname, vid, pid, nep10, usbd, itype)) != ICOM_OK) {
				SetupDiDestroyDeviceInfoList(hDevInfo);
				return rv;
			}
		} else {
			free(usbd);
			free(detail);
		}
	}

	SetupDiDestroyDeviceInfoList(hDevInfo);
	return ICOM_OK;
}

/* Fallback scan for any colorimeter bound to WinUSB under a custom/Zadig DeviceInterfaceGUID */
static int wu_enum_custom_guids(icompaths *p, int upto, wu_enum_dedup *dd) {
	HDEVINFO hDevs;
	DWORD devIdx;

	hDevs = SetupDiGetClassDevsA(NULL, "USB", NULL, DIGCF_PRESENT | DIGCF_ALLCLASSES);
	if (hDevs == INVALID_HANDLE_VALUE)
		return ICOM_OK;

	for (devIdx = 0; ; devIdx++) {
		SP_DEVINFO_DATA devInfo;
		char hwid[1024];
		unsigned int vid = 0, pid = 0;
		devType itype;
		HKEY hKey;

		memset(&devInfo, 0, sizeof(devInfo));
		devInfo.cbSize = sizeof(SP_DEVINFO_DATA);
		if (!SetupDiEnumDeviceInfo(hDevs, devIdx, &devInfo))
			break;

		if (wu_is_devinst_seen(dd, devInfo.DevInst))
			continue;

		memset(hwid, 0, sizeof(hwid));
		if (!SetupDiGetDeviceRegistryPropertyA(hDevs, &devInfo, SPDRP_HARDWAREID,
		                                       NULL, (PBYTE)hwid, sizeof(hwid) - 2, NULL))
			continue;

		{
			const char *hp = hwid;
			while (*hp != '\0') {
				if (wu_parse_vid_pid_str(hp, &vid, &pid))
					break;
				hp += strlen(hp) + 1;
			}
		}

		if ((vid == 0 && pid == 0)
		 || (itype = inst_usb_match(vid, pid, 0)) == instUnknown
		 || p->check_usb_upto(p, upto, itype))
			continue;

		hKey = SetupDiOpenDevRegKey(hDevs, &devInfo, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ);
		if (hKey != INVALID_HANDLE_VALUE) {
			char gbuf[512];
			DWORD gtype = 0, gsize = sizeof(gbuf) - 2;
			memset(gbuf, 0, sizeof(gbuf));
			if (RegQueryValueExA(hKey, "DeviceInterfaceGUIDs", NULL, &gtype, (LPBYTE)gbuf, &gsize) == ERROR_SUCCESS
			 || RegQueryValueExA(hKey, "DeviceInterfaceGUID", NULL, &gtype, (LPBYTE)gbuf, &gsize) == ERROR_SUCCESS) {
				const char *gp = gbuf;
				while (*gp != '\0') {
					GUID customGuid;
					if (wu_parse_guid_string(gp, &customGuid)) {
						int rv = wu_enum_for_guid(p, upto, &customGuid, dd);
						if (rv != ICOM_OK) {
							RegCloseKey(hKey);
							SetupDiDestroyDeviceInfoList(hDevs);
							return rv;
						}
					}
					if (gtype != REG_MULTI_SZ)
						break;
					gp += strlen(gp) + 1;
				}
			}
			RegCloseKey(hKey);
		}
	}

	SetupDiDestroyDeviceInfoList(hDevs);
	return ICOM_OK;
}

/* Add paths to native WinUSB connected instruments */
int usb_get_paths_wu(icompaths *p) {
	wu_enum_dedup dedup;
	int upto, rv;
	size_t g;

	if (!init_winusb())
		return ICOM_OK;

	memset(&dedup, 0, sizeof(dedup));
	upto = p->get_cur_count(p);

	for (g = 0; g < sizeof(g_known_winusb_guids) / sizeof(g_known_winusb_guids[0]); g++) {
		if ((rv = wu_enum_for_guid(p, upto, &g_known_winusb_guids[g], &dedup)) != ICOM_OK)
			return rv;
	}
	if ((rv = wu_enum_custom_guids(p, upto, &dedup)) != ICOM_OK)
		return rv;

	return ICOM_OK;
}

/* Copy usb_idevice contents from icompaths to icom */
int usb_copy_usb_idevice_wu(icoms *d, icompath *s) {
	int i;
	if (s->usbd == NULL) {
		d->usbd = NULL;
		return ICOM_OK;
	}
	if ((d->usbd = (struct usb_idevice *)calloc(sizeof(struct usb_idevice), 1)) == NULL) {
		a1loge(d->log, ICOM_SYS, "usb_copy_usb_idevice_wu: malloc\n");
		return ICOM_SYS;
	}
	if ((d->usbd->dpath = _strdup(s->usbd->dpath)) == NULL) {
		a1loge(d->log, ICOM_SYS, "usb_copy_usb_idevice_wu: malloc\n");
		free(d->usbd);
		d->usbd = NULL;
		return ICOM_SYS;
	}
	d->usbd->is_wu = 1;
	d->usbd->iserialno = s->usbd->iserialno;
	if (s->usbd->SerialNumber != NULL
	 && (d->usbd->SerialNumber = _strdup(s->usbd->SerialNumber)) == NULL) {
		a1loge(d->log, ICOM_SYS, "usb_copy_usb_idevice_wu: malloc\n");
		free(d->usbd->dpath);
		free(d->usbd);
		d->usbd = NULL;
		return ICOM_SYS;
	}
	d->usbd->handle = INVALID_HANDLE_VALUE;

	d->nconfig = s->usbd->nconfig;
	d->config = s->usbd->config;
	d->nifce = s->usbd->nifce;
	for (i = 0; i < 32; i++)
		d->ep[i] = s->usbd->ep[i];
	return ICOM_OK;
}

/* Cleanup and then free a usb dev entry */
void usb_del_usb_idevice_wu(struct usb_idevice *usbd) {
	if (usbd == NULL)
		return;
	if (usbd->dpath != NULL)
		free(usbd->dpath);
	if (usbd->SerialNumber != NULL)
		free(usbd->SerialNumber);
	free(usbd);
}

/* Cleanup any USB specific icoms state */
void usb_del_usb_wu(icoms *p) {
	usb_del_usb_idevice_wu(p->usbd);
}

/* Resolve the WinUSB interface handle for a given interface index */
static PVOID wu_get_iface_handle(icoms *p, int ifc) {
	if (p == NULL || p->usbd == NULL)
		return NULL;
	if (ifc >= 0 && ifc < 32 && p->usbd->winusb_handle[ifc] != NULL)
		return p->usbd->winusb_handle[ifc];
	return p->usbd->winusb_handle[0];
}

/* Close an open WinUSB port */
void usb_close_port_wu(icoms *p) {
	a1logd(p->log, 6, "usb_close_port_wu: called\n");

	if (p->is_open && p->usbd != NULL) {
		int iface;
		for (iface = 31; iface >= 1; iface--) {
			if (p->usbd->winusb_handle[iface] != NULL) {
				pWinUsb_Free(p->usbd->winusb_handle[iface]);
				p->usbd->winusb_handle[iface] = NULL;
			}
		}
		if (p->usbd->winusb_handle[0] != NULL) {
			pWinUsb_Free(p->usbd->winusb_handle[0]);
			p->usbd->winusb_handle[0] = NULL;
		}
		if (p->usbd->handle != INVALID_HANDLE_VALUE && p->usbd->handle != NULL) {
			CloseHandle(p->usbd->handle);
			p->usbd->handle = INVALID_HANDLE_VALUE;
		}
		a1logd(p->log, 6, "usb_close_port_wu: usb port has been freed and closed\n");
	}
	p->is_open = 0;

	usb_delete_from_cleanup_list(p);
}

/* Open a WinUSB port */
static int usb_open_port_wu(
icoms *p,
int    config,
int    wr_ep,
int    rd_ep,
icomuflags usbflags,
int retries,
char **pnames
) {
	int tries = 0;
	a1logd(p->log, 8, "usb_open_port_wu: Make sure USB port is open, tries %d\n", retries);

	if (p->is_open)
		p->close_port(p);

	if (!p->is_open) {
		int i, iface;

		if (config != 1) {
			a1loge(p->log, ICOM_NOTS, "usb_open_port_wu: native WinUSB driver only supports config 1 (got %d)\n", config);
			return ICOM_NOTS;
		}

		if (!init_winusb())
			return ICOM_SYS;

		for (tries = 0; retries >= 0; retries--, tries++) {
			a1logd(p->log, 8, "usb_open_port_wu: About to open '%s'\n", p->usbd->dpath);
			if (tries > 0)
				msec_sleep(77);

			p->usbd->handle = CreateFileA(p->usbd->dpath,
			                              GENERIC_READ | GENERIC_WRITE,
			                              FILE_SHARE_READ | FILE_SHARE_WRITE,
			                              NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
			if (p->usbd->handle == INVALID_HANDLE_VALUE) {
				a1logd(p->log, 8, "usb_open_port_wu: CreateFile '%s' failed (%lu)\n",
				       p->usbd->dpath, GetLastError());
				if (retries <= 0) {
					a1logw(p->log, "usb_open_port_wu: open '%s' failed (%lu) (Device being used ?)\n",
					       p->usbd->dpath, GetLastError());
					return ICOM_SYS;
				}
				continue;
			}

			if (!pWinUsb_Initialize(p->usbd->handle, &p->usbd->winusb_handle[0])) {
				DWORD werr = GetLastError();
				CloseHandle(p->usbd->handle);
				p->usbd->handle = INVALID_HANDLE_VALUE;
				a1logd(p->log, 8, "usb_open_port_wu: WinUsb_Initialize failed (%lu)\n", werr);
				if (retries <= 0) {
					a1logw(p->log, "usb_open_port_wu: WinUsb_Initialize failed (%lu)\n", werr);
					return ICOM_SYS;
				}
				continue;
			}

			p->uflags = usbflags;
			break;
		}

		p->cconfig = 1;

		/* Claim any associated interfaces (1 .. nifce-1) */
		if (pWinUsb_GetAssociatedInterface != NULL) {
			for (iface = 1; iface < p->nifce && iface < 32; iface++) {
				if (!pWinUsb_GetAssociatedInterface(p->usbd->winusb_handle[0],
				                                    (UCHAR)(iface - 1),
				                                    &p->usbd->winusb_handle[iface])) {
					a1logd(p->log, 2, "usb_open_port_wu: GetAssociatedInterface(%d) returned %lu\n",
					       iface - 1, GetLastError());
				}
			}
		}

		/* Ensure IN endpoints allow partial/short packet reads cleanly */
		for (i = 0; i < 32; i++) {
			if (!p->ep[i].valid)
				continue;
			if ((p->ep[i].addr & IUSB_ENDPOINT_DIR_MASK) == IUSB_ENDPOINT_IN) {
				UCHAR allowPartial = 1;
				PVOID wh = wu_get_iface_handle(p, p->ep[i].ifaceno);
				if (wh != NULL) {
					pWinUsb_SetPipePolicy(wh, (UCHAR)p->ep[i].addr,
					                      WU_ALLOW_PARTIAL_READS, sizeof(UCHAR), &allowPartial);
				}
			}
		}

		/* Clear any errors unless instrument requested icomuf_no_open_clear */
		if (!(p->uflags & icomuf_no_open_clear)) {
			for (i = 0; i < 32; i++) {
				if (!p->ep[i].valid)
					continue;
				p->usb_clearhalt(p, p->ep[i].addr);
			}
		}

		p->wr_ep = wr_ep;
		p->rd_ep = rd_ep;
		p->rd_qa = p->EPINFO(rd_ep).packetsize;
		if (p->rd_qa == 0)
			p->rd_qa = 8;
		p->is_open = 1;
		a1logd(p->log, 8, "usb_open_port_wu: USB port is now open\n");

		/* Read the device serial number string descriptor if available */
		if (p->usbd->iserialno != 0 && p->usbd->SerialNumber == NULL) {
			unsigned char sbuf[IUSB_DESC_TYPE_STRING_MAX_SIZE];
			int se = 0, retsz = 0;

			if (((se = icoms_usb_control_msg_wu(p, &retsz,
				IUSB_REQ_DEV_TO_HOST | IUSB_REQ_TYPE_STANDARD | IUSB_REQ_RECIP_DEVICE,
				IUSB_REQ_GET_DESCRIPTOR,
				(IUSB_DESC_TYPE_STRING << 8) | p->usbd->iserialno, 0,
				sbuf, IUSB_DESC_TYPE_STRING_MAX_SIZE, 200)) != ICOM_OK && se != ICOM_SHORT)
			 || retsz < IUSB_DESC_TYPE_STRING_MIN_SIZE) {
				a1logd(p->log, 1, "usb_open_port_wu: failed to read serial string (0x%x, %d)\n", se, retsz);
			} else {
				unsigned int slen = sbuf[0];
				if (slen > 2 && (slen & 1) == 0 && slen <= (unsigned int)retsz) {
					icmUTF16 u16[IUSB_DESC_TYPE_STRING_MAX_SIZE / 2];
					unsigned int j;
					size_t s8len;

					slen = (slen - 2) / 2;
					for (j = 0; j < slen; j++)
						u16[j] = usb2ushort(sbuf + 2 + j * 2);
					u16[j] = 0;

					s8len = icmUTF16toUTF8(NULL, NULL, u16);
					if ((p->usbd->SerialNumber = (char *)calloc(s8len, 1)) == NULL) {
						a1loge(p->log, ICOM_SYS, "usb_open_port_wu: calloc failed!\n");
						usb_close_port_wu(p);
						return ICOM_SYS;
					}
					icmUTF16toUTF8(NULL, (unsigned char *)p->usbd->SerialNumber, u16);
					a1logd(p->log, 6, "usb_open_port_wu: got USB serial no '%s'\n", p->usbd->SerialNumber);
				}
			}
		}
	}

	usb_install_signal_handlers(p);
	return ICOM_OK;
}

/* Bulk / interrupt USB pipe transaction via WinUSB */
static int icoms_usb_transaction_wu(
	icoms *p,
	usb_cancelt *cancelt,
	int *transferred,
	icom_usb_trantype ttype,
	unsigned char endpoint,
	unsigned char *buffer,
	int length,
	unsigned int timeout
) {
	int rv = ICOM_OK;
	int dirw = (endpoint & IUSB_ENDPOINT_DIR_MASK) == IUSB_ENDPOINT_OUT ? 1 : 0;
	OVERLAPPED olaps;
	DWORD xlength = 0;
	wu_cancel_ctx wcancel;
	PVOID wh;
	BOOL ok;

	if (transferred != NULL)
		*transferred = 0;

	if (ttype != icom_usb_trantype_interrutpt
	 && ttype != icom_usb_trantype_bulk) {
		return ICOM_SYS;
	}

	if (p == NULL || p->usbd == NULL)
		return ICOM_SYS;

	memset(&olaps, 0, sizeof(olaps));
	if ((olaps.hEvent = CreateEvent(NULL, TRUE, FALSE, NULL)) == NULL)
		return ICOM_SYS;

	in_usb_rw++;
	a1logd(p->log, 8, "icoms_usb_transaction_wu: req type 0x%x ep 0x%x size %d\n", ttype, endpoint, length);

	wh = wu_get_iface_handle(p, p->EPINFO(endpoint).ifaceno);
	if (wh == NULL) {
		rv = ICOM_SYS;
		goto done;
	}

	wcancel.iface_handle = wh;
	wcancel.dev_handle = p->usbd->handle;
	wcancel.olap = &olaps;
	wcancel.endpoint = endpoint;

	ok = dirw ? pWinUsb_WritePipe(wh, endpoint, buffer, (ULONG)length, &xlength, &olaps)
	          : pWinUsb_ReadPipe(wh, endpoint, buffer, (ULONG)length, &xlength, &olaps);
	if (!ok) {
		DWORD werr = GetLastError();
		if (werr != ERROR_IO_PENDING) {
			rv = (werr == ERROR_SEM_TIMEOUT) ? ICOM_TO : (dirw ? ICOM_USBW : ICOM_USBR);
			goto done;
		}

		if (cancelt != NULL) {
			amutex_lock(cancelt->cmtx);
			cancelt->hcancel = (void *)&wcancel;
			cancelt->state = 1;
			amutex_unlock(cancelt->condx);
			amutex_unlock(cancelt->cmtx);
		}

		if (WaitForSingleObject(olaps.hEvent, timeout > 0 ? timeout : INFINITE) == WAIT_TIMEOUT) {
			if (pCancelIoEx != NULL)
				pCancelIoEx(p->usbd->handle, &olaps);
			pWinUsb_AbortPipe(wh, endpoint);
			rv = ICOM_TO;
		}

		if (!pWinUsb_GetOverlappedResult(wh, &olaps, &xlength, TRUE)) {
			DWORD gerr = GetLastError();
			if (rv == ICOM_OK) {
				if (gerr == ERROR_SEM_TIMEOUT)
					rv = ICOM_TO;
				else if (gerr == ERROR_OPERATION_ABORTED)
					rv = ICOM_CANC;
				else
					rv = dirw ? ICOM_USBW : ICOM_USBR;
			}
		}
	}

done:;
	if (cancelt != NULL) {
		amutex_lock(cancelt->cmtx);
		cancelt->hcancel = (void *)NULL;
		if (cancelt->state == 0)
			amutex_unlock(cancelt->condx);
		cancelt->state = 2;
		amutex_unlock(cancelt->cmtx);
	}

	CloseHandle(olaps.hEvent);

	if (transferred != NULL)
		*transferred = (int)xlength;

	if (rv == ICOM_OK && (int)xlength != length)
		rv |= ICOM_SHORT;

	if (in_usb_rw < 0)
		exit(0);

	in_usb_rw--;

	a1logd(p->log, 8, "icoms_usb_transaction_wu: returning err 0x%x and %lu bytes\n", rv, xlength);
	return rv;
}

/* Control transfer via WinUSB */
static int icoms_usb_control_msg_wu(
	icoms *p,
	int *transferred,
	int requesttype,
	int request,
	int value,
	int index,
	unsigned char *bytes,
	int size,
	int timeout
) {
	int rv = ICOM_OK;
	int dirw = (requesttype & IUSB_REQ_DIR_MASK) == IUSB_REQ_HOST_TO_DEV ? 1 : 0;
	PVOID wh;
	WU_WINUSB_SETUP_PACKET spkt;
	OVERLAPPED olaps;
	DWORD xlength = 0;
	ULONG to_ms;
	BOOL ok;
	int retsz;

	a1logd(p->log, 8, "icoms_usb_control_msg_wu: type 0x%x req 0x%x size %d\n", requesttype, request, size);

	if (transferred != NULL)
		*transferred = 0;

	if (p == NULL || p->usbd == NULL)
		return ICOM_SYS;

	wh = p->usbd->winusb_handle[0];
	if (wh == NULL)
		return ICOM_SYS;

	/* Handle standard USB requests intercepted by WinUSB */
	if ((requesttype & IUSB_REQ_TYPE_MASK) == IUSB_REQ_TYPE_STANDARD) {
		if (request == IUSB_REQ_GET_DESCRIPTOR && !dirw) {
			if (!pWinUsb_GetDescriptor(wh, (UCHAR)((value >> 8) & 0xff), (UCHAR)(value & 0xff),
			                           (USHORT)(index & 0xffff), bytes, (ULONG)size, &xlength)) {
				return ICOM_USBR;
			}
			if (transferred != NULL)
				*transferred = (int)xlength;
			if ((int)xlength != size)
				rv |= ICOM_SHORT;
			return rv;
		} else if (request == IUSB_REQ_SET_CONFIGURATION && dirw) {
			return (value == 1) ? ICOM_OK : ICOM_NOTS;
		} else if (request == IUSB_REQ_SET_INTERFACE && dirw && pWinUsb_SetCurrentAlternateSetting != NULL) {
			PVOID iwh = wu_get_iface_handle(p, index & 0xff);
			return pWinUsb_SetCurrentAlternateSetting(iwh, (UCHAR)(value & 0xff)) ? ICOM_OK : ICOM_USBW;
		} else if (request == IUSB_REQ_GET_INTERFACE && !dirw && size >= 1 && bytes != NULL
		        && pWinUsb_GetCurrentAlternateSetting != NULL) {
			PVOID iwh = wu_get_iface_handle(p, index & 0xff);
			if (!pWinUsb_GetCurrentAlternateSetting(iwh, bytes))
				return ICOM_USBR;
			if (transferred != NULL)
				*transferred = 1;
			if (size != 1)
				rv |= ICOM_SHORT;
			return rv;
		} else if (request == IUSB_REQ_CLEAR_FEATURE
		        && (requesttype & IUSB_REQ_RECIP_MASK) == IUSB_REQ_RECIP_ENDPOINT
		        && value == IUSB_FEATURE_EP_HALT) {
			return p->usb_clearhalt(p, index & 0xff);
		}
	}

	if ((requesttype & IUSB_REQ_RECIP_MASK) == IUSB_REQ_RECIP_INTERFACE) {
		wh = wu_get_iface_handle(p, index & 0xff);
	}

	to_ms = (timeout > 0) ? (ULONG)timeout : WU_DEFAULT_TIMEOUT;
	pWinUsb_SetPipePolicy(wh, 0x00, WU_PIPE_TRANSFER_TIMEOUT, sizeof(ULONG), &to_ms);

	spkt.RequestType = (UCHAR)(requesttype & 0xff);
	spkt.Request     = (UCHAR)(request & 0xff);
	spkt.Value       = (USHORT)(value & 0xffff);
	spkt.Index       = (USHORT)(index & 0xffff);
	spkt.Length      = (USHORT)(size & 0xffff);

	memset(&olaps, 0, sizeof(olaps));
	if ((olaps.hEvent = CreateEvent(NULL, TRUE, FALSE, NULL)) == NULL)
		return ICOM_SYS;

	ok = pWinUsb_ControlTransfer(wh, spkt, (size > 0) ? bytes : NULL,
	                             (ULONG)size, &xlength, &olaps);
	if (!ok) {
		DWORD werr = GetLastError();
		if (werr != ERROR_IO_PENDING) {
			CloseHandle(olaps.hEvent);
			return (werr == ERROR_SEM_TIMEOUT) ? ICOM_TO : (dirw ? ICOM_USBW : ICOM_USBR);
		}

		if (WaitForSingleObject(olaps.hEvent, timeout > 0 ? (DWORD)(timeout + 100) : INFINITE) == WAIT_TIMEOUT) {
			if (pCancelIoEx != NULL)
				pCancelIoEx(p->usbd->handle, &olaps);
			pWinUsb_AbortPipe(wh, 0x00);
			rv = ICOM_TO;
		}

		if (!pWinUsb_GetOverlappedResult(wh, &olaps, &xlength, TRUE)) {
			DWORD gerr = GetLastError();
			if (rv == ICOM_OK) {
				if (gerr == ERROR_SEM_TIMEOUT)
					rv = ICOM_TO;
				else if (gerr == ERROR_OPERATION_ABORTED)
					rv = ICOM_CANC;
				else
					rv = dirw ? ICOM_USBW : ICOM_USBR;
			}
		}
	}

	CloseHandle(olaps.hEvent);
	retsz = (int)xlength;
	if (transferred != NULL)
		*transferred = retsz;
	if (rv == ICOM_OK && retsz != size)
		rv |= ICOM_SHORT;

	a1logd(p->log, 8, "icoms_usb_control_msg_wu: returning err 0x%x and %d bytes\n", rv, retsz);
	return rv;
}

/* Cancel pending WinUSB pipe I/O from another thread */
int icoms_usb_cancel_io_wu(
	icoms *p,
	usb_cancelt *cancelt
) {
	int rv = ICOM_OK;
	amutex_lock(cancelt->cmtx);
	if (cancelt->hcancel != NULL) {
		wu_cancel_ctx *wcancel = (wu_cancel_ctx *)cancelt->hcancel;
		if (pCancelIoEx != NULL && wcancel->dev_handle != INVALID_HANDLE_VALUE)
			pCancelIoEx(wcancel->dev_handle, wcancel->olap);
		if (!pWinUsb_AbortPipe(wcancel->iface_handle, wcancel->endpoint)) {
			a1logd(p->log, 1, "icoms_usb_cancel_io_wu: AbortPipe failed (%lu)\n", GetLastError());
			rv = ICOM_USBW;
		}
	}
	amutex_unlock(cancelt->cmtx);
	return rv;
}

/* Reset endpoint pipe state via WinUSB */
int icoms_usb_resetep_wu(
	icoms *p,
	int ep
) {
	PVOID wh;
	if (p == NULL || p->usbd == NULL)
		return ICOM_SYS;
	wh = wu_get_iface_handle(p, p->EPINFO(ep).ifaceno);
	if (wh == NULL || !pWinUsb_ResetPipe(wh, (UCHAR)ep)) {
		a1logd(p->log, 1, "icoms_usb_resetep_wu ep 0x%x failed (%lu)\n", ep, GetLastError());
		return ICOM_USBW;
	}
	return ICOM_OK;
}

/* Clear halt condition on an endpoint via WinUSB */
int icoms_usb_clearhalt_wu(
	icoms *p,
	int ep
) {
	return icoms_usb_resetep_wu(p, ep);
}
