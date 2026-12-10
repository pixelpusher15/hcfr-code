// SixGTimings.inc - Murideo SIX-G (GEN2 8K) output timings for 0x0061 (Change Timing).
//
// Row format matches the SEVEN-G table (Generators/GDIGenerator.cpp): { group, name, id }.
// Source: Murideo "SG01H-40G-S04 UART CMD V0.33" (the SIX-G-8KM command document), the
// timing table under Table-4; ids are that table's hex indices, names shortened to the
// SEVEN-G table's style with the document's own wording in the trailing comment. Ids 0-59
// carry the same meaning as on the SEVEN-G; the SIX-G adds the geometry, high-rate and
// 8K timings and lacks the SEVEN-G's 2K-DCI and extra VESA entries.

// ---- HD ----
	{ "HD", "720p 60Hz", 12 },	// CEAVIC 1280x720P_60Hz
	{ "HD", "720p 59.94Hz", 13 },	// CEAVIC 1280x720P_59.94Hz
	{ "HD", "1080i 60Hz", 14 },	// CEAVIC 1920x1080I_60Hz
	{ "HD", "1080i 59.94Hz", 15 },	// CEAVIC 1920x1080I_59.94Hz
	{ "HD", "1080p 30Hz", 16 },	// CEAVIC 1920x1080p_30Hz
	{ "HD", "1080p 29.97Hz", 17 },	// CEAVIC 1920x1080p_29.97Hz
	{ "HD", "1080p 24Hz", 18 },	// CEAVIC 1920x1080P_24Hz
	{ "HD", "1080p 23.976Hz", 19 },	// CEAVIC 1920x1080P_23.976Hz
	{ "HD", "1080p 60Hz", 20 },	// CEAVIC 1920x1080P_60Hz
	{ "HD", "1080p 59.94Hz", 21 },	// CEAVIC 1920x1080P_59.94Hz
	{ "HD", "720p 50Hz", 24 },	// CEAVIC 1280x720P_50Hz
	{ "HD", "1080i 50Hz", 25 },	// CEAVIC 1920x1080I_50Hz
	{ "HD", "1080p 25Hz", 26 },	// CEAVIC 1920x1080p_25Hz
	{ "HD", "1080p 50Hz", 27 },	// CEAVIC 1920x1080P_50Hz

// ---- UHD ----
	{ "UHD", "2160p 30Hz", 28 },	// HDMIVIC 4Kx2K_30Hz
	{ "UHD", "2160p 29.97Hz", 29 },	// HDMIVIC 4Kx2K_29.97Hz
	{ "UHD", "2160p 25Hz", 30 },	// HDMIVIC 4Kx2K_25Hz
	{ "UHD", "2160p 24Hz", 31 },	// HDMIVIC 4Kx2K_24Hz
	{ "UHD", "2160p 23.98Hz", 32 },	// HDMIVIC 4Kx2K_23.98Hz
	{ "UHD", "2160p 60Hz", 34 },	// H20_3840x2160_60Hz
	{ "UHD", "2160p 59.94Hz", 35 },	// H20_3840x2160_59.94Hz
	{ "UHD", "2160p 50Hz", 36 },	// H20_3840x2160_50Hz

// ---- High rate ----
	{ "High rate", "1080p 120Hz", 81 },	// CEAVIC 1920x1080P_120Hz
	{ "High rate", "1080p 119Hz", 82 },	// CEAVIC 1920x1080P_119Hz
	{ "High rate", "1080p 100Hz", 102 },	// CEAVIC 1920x1080P_100Hz
	{ "High rate", "2160p 100Hz", 107 },	// H21_3840x2160_100Hz
	{ "High rate", "2160p 120Hz", 108 },	// H21_3840x2160_120Hz
	{ "High rate", "2160p 119Hz", 109 },	// H21_3840x2160_119Hz

// ---- 8K ----
	{ "8K", "4320p 30Hz", 110 },	// H21_7680x4320_30Hz
	{ "8K", "4320p 29Hz", 111 },	// H21_7680x4320_29Hz
	{ "8K", "4320p 25Hz", 112 },	// H21_7680x4320_25Hz
	{ "8K", "4320p 24Hz", 113 },	// H21_7680x4320_24Hz
	{ "8K", "4320p 23Hz", 114 },	// H21_7680x4320_23Hz
	{ "8K", "4320p 60Hz", 115 },	// H21_7680x4320_60Hz
	{ "8K", "4320p 59Hz", 116 },	// H21_7680x4320_59Hz
	{ "8K", "4320p 50Hz", 117 },	// H21_7680x4320_50Hz
	{ "8K", "4320p 48Hz", 118 },	// H21_7680x4320_48Hz
	{ "8K", "4320p 47Hz", 119 },	// H21_7680x4320_47Hz

// ---- 4K-DCI ----
	{ "4K-DCI", "4096x2160 24Hz", 33 },	// SMPTE 4Kx2K_24Hz
	{ "4K-DCI", "4096x2160 30Hz", 53 },	// SMPTE 4Kx2K_30Hz
	{ "4K-DCI", "4096x2160 29.97Hz", 54 },	// SMPTE 4Kx2K_29.97Hz
	{ "4K-DCI", "4096x2160 25Hz", 55 },	// SMPTE 4Kx2K_25Hz
	{ "4K-DCI", "4096x2160 23.98Hz", 56 },	// SMPTE 4Kx2K_23.98Hz
	{ "4K-DCI", "4096x2160 60Hz", 57 },	// H20_SMPTE 4Kx2K_60Hz
	{ "4K-DCI", "4096x2160 59.94Hz", 58 },	// H20_SMPTE 4Kx2K_59.94Hz
	{ "4K-DCI", "4096x2160 50Hz", 59 },	// H20_SMPTE 4Kx2K_50Hz

// ---- Geometry ----
	{ "Geometry", "3840x2160 30Hz", 60 },	// 3840x2160 30Hz (Geometry)
	{ "Geometry", "3840x2160 29.97Hz", 61 },	// 3840x2160 29.97Hz (Geometry)
	{ "Geometry", "3840x2160 25Hz", 62 },	// 3840x2160 25Hz (Geometry)
	{ "Geometry", "3840x2160 24Hz", 63 },	// 3840x2160 24Hz (Geometry)
	{ "Geometry", "3840x2160 23.98Hz", 64 },	// 3840x2160 23.98Hz (Geometry)
	{ "Geometry", "3840x2160 60Hz", 65 },	// 3840x2160 60Hz (Geometry)
	{ "Geometry", "3840x2160 59.94Hz", 66 },	// 3840x2160 59.94Hz (Geometry)
	{ "Geometry", "3840x2160 50Hz", 67 },	// 3840x2160 50Hz (Geometry)

// ---- VESA ----
	{ "VESA", "640x480 60Hz", 0 },	// VESA 640x480P_60Hz
	{ "VESA", "800x600 60Hz", 1 },	// VESA 800x600P_60Hz
	{ "VESA", "1024x768 60Hz", 2 },	// VESA 1024x768P_60Hz
	{ "VESA", "1280x768 60Hz", 3 },	// VESA 1280x768P_60Hz
	{ "VESA", "1360x768 60Hz", 4 },	// VESA 1360x768P_60Hz
	{ "VESA", "1280x960 60Hz", 5 },	// VESA 1280x960P_60Hz
	{ "VESA", "1280x1024 60Hz", 6 },	// VESA 1280x1024P_60Hz
	{ "VESA", "1400x1050 60Hz", 7 },	// VESA 1400x1050P_60Hz
	{ "VESA", "1600x1200 60Hz", 8 },	// VESA 1600x1200P_60Hz
	{ "VESA", "1920x1200 60Hz", 9 },	// VESA 1920x1200P_60Hz

// ---- SD ----
	{ "SD", "480i 60Hz", 10 },	// CEAVIC 1440x480I_60Hz
	{ "SD", "480p 60Hz", 11 },	// CEAVIC 720x480P_60Hz
	{ "SD", "576i 50Hz", 22 },	// CEAVIC 1440x576I_50Hz
	{ "SD", "576p 50Hz", 23 },	// CEAVIC 720x576P_50Hz

// ---- 3D ----
	{ "3D", "720p 60Hz (3D-FP)", 37 },	// FP3D_1280x720P_60Hz
	{ "3D", "720p 59.94Hz (3D-FP)", 38 },	// FP3D_1280x720P_59.94Hz
	{ "3D", "1080p 24Hz (3D-FP)", 39 },	// FP3D_1920x1080P_24Hz
	{ "3D", "1080p 23.976Hz (3D-FP)", 40 },	// FP3D_1920x1080P_23.976Hz
	{ "3D", "720p 50Hz (3D-FP)", 41 },	// FP3D_1280x720P_50Hz

// ---- Auto ----
	{ "Auto", "TV Preferred Timing", 42 },	// AUTO

// ---- Custom ----
	{ "Custom", "USER-1", 43 },	// User1 define
	{ "Custom", "USER-2", 44 },	// User2 define
	{ "Custom", "USER-3", 45 },	// User3 define
	{ "Custom", "USER-4", 46 },	// User4 define
	{ "Custom", "USER-5", 47 },	// User5 define
	{ "Custom", "USER-6", 48 },	// User6 define
	{ "Custom", "USER-7", 49 },	// User7 define
	{ "Custom", "USER-8", 50 },	// User8 define
	{ "Custom", "USER-9", 51 },	// User9 define
	{ "Custom", "USER-10", 52 },	// User10 define
