/* PS5XR's exports of libSceHmd2 and libSceVrTracker2 at their offsets in each firmware's build,
 * for when sceKernelDlsym can't find them (the libraries keep them out of their symbol tables).
 * PS5VR's tables (ps5vr/tools/gen_export_table.py), cut to what PS5XR calls; 9.00 generated from
 * a community dump the same way. A table is used only when its anchor string sits at its offset
 * in the loaded library, so it can't be used on another build. Builds that several firmware share
 * (checked from their libraries):
 *   1360  13.20, 13.40 (VrTracker2), 13.60      1240  12.20, 12.40
 *   1000  10.00, 10.01, 10.20, 10.40, 10.60     1160  11.60
 *   900, 840, 761 (7.20, 7.61), 650, 602, 550   their own
 * 6.02's and 6.50's VrTracker2 hold every string at the same place with exports 0xb0 apart: their
 * anchors are bytes of .eh_frame_hdr's table of function starts, where the two builds differ
 * (gen_export_table.py --unlike), so neither build takes the other's table.
 * Any other firmware: gv-tool's exports file (psvr2.c, exports_file_resolve). */
static const export_sig_t klibSceHmd2Exports_1360[] = {
  {"sceHmd2GazeGetResult", 0x35510},
  {"sceHmd2InternalGazeStart", 0x31b60},
  {"sceHmd2InternalGazeStop", 0x31b80},
  {"sceHmd2Initialize", 0x2a670},
  {"sceHmd2Open", 0x2a740},
  {"sceHmd2GetDeviceInformation", 0x2ab90},
  {"sceHmd2GetFieldOfViewWithoutHandle", 0x27940},
  {"sceHmd2ReprojectionQueryBufferSizeAlign", 0x218c0},
  {"sceHmd2ReprojectionQueryDisplayBufferSizeAlign", 0x21940},
  {"sceHmd2ReprojectionInitialize", 0x21a00},
  {"sceHmd2ReprojectionEnableVrMode", 0x21f00},
  {"sceHmd2ReprojectionDisableVrMode", 0x21f90},
  {"sceHmd2ReprojectionBeginFrame", 0x220d0},
  {"sceHmd2ReprojectionGetPredictedDisplayTime", 0x220e0},
  {"sceHmd2ReprojectionSetParam", 0x22110},
  {"sceHmd2ReprojectionSetRenderConfig", 0x22130},
  {"sceHmd2ReprojectionGetMirroringWorkMemorySizeAlign", 0x221b0},
  {"sceHmd2ReprojectionGetMirroringDisplayBufferSizeAlign", 0x221c0},
  {"sceHmd2ReprojectionSetMirroringOption", 0x222c0},
  {"sceHmd2ReprojectionEnableMirroring", 0x221d0},
  {"sceHmd2ReprojectionDisableMirroring", 0x22250},
  {"sceHmd2ReprojectionTerminate", 0x21df0},
  {"sceHmd2Close", 0x2a8e0},
  {"sceHmd2Terminate", 0x2a710},
  {"sceHmd2SetVibration", 0x2ae00},
};
static const export_anchor_t klibSceHmd2Anchor_1360 = {0x7c686, "Not Initialized"};
static const export_sig_t klibSceVrTracker2Exports_1360[] = {
  {"sceVrTracker2QueryMemory", 0xe0},
  {"sceVrTracker2Initialize", 0x230},
  {"sceVrTracker2RegisterDevice", 0x11e0},
  {"sceVrTracker2GetResult", 0x2890},
  {"sceVrTracker2UnregisterDevice", 0x13d0},
  {"sceVrTracker2Finalize", 0x1140},
};
static const export_anchor_t klibSceVrTracker2Anchor_1360 = {0x1225e5, "MININLIERS-FOR-MULTICAMSTRICTGRAVITYBOOT"};
static const export_sig_t klibSceHmd2Exports_1240[] = {
  {"sceHmd2GazeGetResult", 0x35110},
  {"sceHmd2InternalGazeStart", 0x31760},
  {"sceHmd2InternalGazeStop", 0x31780},
  {"sceHmd2Initialize", 0x2a260},
  {"sceHmd2Open", 0x2a330},
  {"sceHmd2GetDeviceInformation", 0x2a780},
  {"sceHmd2GetFieldOfViewWithoutHandle", 0x27520},
  {"sceHmd2ReprojectionQueryBufferSizeAlign", 0x21470},
  {"sceHmd2ReprojectionQueryDisplayBufferSizeAlign", 0x214f0},
  {"sceHmd2ReprojectionInitialize", 0x215b0},
  {"sceHmd2ReprojectionEnableVrMode", 0x21ab0},
  {"sceHmd2ReprojectionDisableVrMode", 0x21b40},
  {"sceHmd2ReprojectionBeginFrame", 0x21c80},
  {"sceHmd2ReprojectionGetPredictedDisplayTime", 0x21c90},
  {"sceHmd2ReprojectionSetParam", 0x21cc0},
  {"sceHmd2ReprojectionSetRenderConfig", 0x21ce0},
  {"sceHmd2ReprojectionGetMirroringWorkMemorySizeAlign", 0x21d60},
  {"sceHmd2ReprojectionGetMirroringDisplayBufferSizeAlign", 0x21d70},
  {"sceHmd2ReprojectionSetMirroringOption", 0x21e70},
  {"sceHmd2ReprojectionEnableMirroring", 0x21d80},
  {"sceHmd2ReprojectionDisableMirroring", 0x21e00},
  {"sceHmd2ReprojectionTerminate", 0x219a0},
  {"sceHmd2Close", 0x2a4d0},
  {"sceHmd2Terminate", 0x2a300},
  {"sceHmd2SetVibration", 0x2a9f0},
};
static const export_anchor_t klibSceHmd2Anchor_1240 = {0x7c67e, "Not Initialized"};
static const export_sig_t klibSceVrTracker2Exports_1240[] = {
  {"sceVrTracker2QueryMemory", 0xe0},
  {"sceVrTracker2Initialize", 0x230},
  {"sceVrTracker2RegisterDevice", 0x11b0},
  {"sceVrTracker2GetResult", 0x2870},
  {"sceVrTracker2UnregisterDevice", 0x13a0},
  {"sceVrTracker2Finalize", 0x1110},
};
static const export_anchor_t klibSceVrTracker2Anchor_1240 = {0x1232e5, "MININLIERS-FOR-MULTICAMSTRICTGRAVITYBOOT"};
static const export_sig_t klibSceHmd2Exports_1160[] = {
  {"sceHmd2GazeGetResult", 0x34f50},
  {"sceHmd2InternalGazeStart", 0x315a0},
  {"sceHmd2InternalGazeStop", 0x315c0},
  {"sceHmd2Initialize", 0x2a0c0},
  {"sceHmd2Open", 0x2a190},
  {"sceHmd2GetDeviceInformation", 0x2a5e0},
  {"sceHmd2GetFieldOfViewWithoutHandle", 0x27360},
  {"sceHmd2ReprojectionQueryBufferSizeAlign", 0x21340},
  {"sceHmd2ReprojectionQueryDisplayBufferSizeAlign", 0x213c0},
  {"sceHmd2ReprojectionInitialize", 0x21480},
  {"sceHmd2ReprojectionEnableVrMode", 0x21980},
  {"sceHmd2ReprojectionDisableVrMode", 0x21a10},
  {"sceHmd2ReprojectionBeginFrame", 0x21b50},
  {"sceHmd2ReprojectionGetPredictedDisplayTime", 0x21b60},
  {"sceHmd2ReprojectionSetParam", 0x21b90},
  {"sceHmd2ReprojectionSetRenderConfig", 0x21bb0},
  {"sceHmd2ReprojectionGetMirroringWorkMemorySizeAlign", 0x21c30},
  {"sceHmd2ReprojectionGetMirroringDisplayBufferSizeAlign", 0x21c40},
  {"sceHmd2ReprojectionSetMirroringOption", 0x21d40},
  {"sceHmd2ReprojectionEnableMirroring", 0x21c50},
  {"sceHmd2ReprojectionDisableMirroring", 0x21cd0},
  {"sceHmd2ReprojectionTerminate", 0x21870},
  {"sceHmd2Close", 0x2a330},
  {"sceHmd2Terminate", 0x2a160},
  {"sceHmd2SetVibration", 0x2a850},
};
static const export_anchor_t klibSceHmd2Anchor_1160 = {0x136ab2, "Not Initialized"};
static const export_sig_t klibSceVrTracker2Exports_1160[] = {
  {"sceVrTracker2QueryMemory", 0xe0},
  {"sceVrTracker2Initialize", 0x230},
  {"sceVrTracker2RegisterDevice", 0x11a0},
  {"sceVrTracker2GetResult", 0x2860},
  {"sceVrTracker2UnregisterDevice", 0x1390},
  {"sceVrTracker2Finalize", 0x1100},
};
static const export_anchor_t klibSceVrTracker2Anchor_1160 = {0x11ae8d, "MININLIERS-FOR-MULTICAMSTRICTGRAVITYBOOT"};
static const export_sig_t klibSceHmd2Exports_1000[] = {
  {"sceHmd2GazeGetResult", 0x34de0},
  {"sceHmd2InternalGazeStart", 0x31400},
  {"sceHmd2InternalGazeStop", 0x31420},
  {"sceHmd2Initialize", 0x29f40},
  {"sceHmd2Open", 0x2a000},
  {"sceHmd2GetDeviceInformation", 0x2a450},
  {"sceHmd2GetFieldOfViewWithoutHandle", 0x27240},
  {"sceHmd2ReprojectionQueryBufferSizeAlign", 0x212a0},
  {"sceHmd2ReprojectionQueryDisplayBufferSizeAlign", 0x21320},
  {"sceHmd2ReprojectionInitialize", 0x213c0},
  {"sceHmd2ReprojectionEnableVrMode", 0x21890},
  {"sceHmd2ReprojectionDisableVrMode", 0x21920},
  {"sceHmd2ReprojectionBeginFrame", 0x21a70},
  {"sceHmd2ReprojectionGetPredictedDisplayTime", 0x21a80},
  {"sceHmd2ReprojectionSetParam", 0x21ab0},
  {"sceHmd2ReprojectionSetRenderConfig", 0x21ad0},
  {"sceHmd2ReprojectionGetMirroringWorkMemorySizeAlign", 0x21b50},
  {"sceHmd2ReprojectionGetMirroringDisplayBufferSizeAlign", 0x21b60},
  {"sceHmd2ReprojectionSetMirroringOption", 0x21c60},
  {"sceHmd2ReprojectionEnableMirroring", 0x21b70},
  {"sceHmd2ReprojectionDisableMirroring", 0x21bf0},
  {"sceHmd2ReprojectionTerminate", 0x21780},
  {"sceHmd2Close", 0x2a1a0},
  {"sceHmd2Terminate", 0x29fd0},
  {"sceHmd2SetVibration", 0x2a6c0},
};
static const export_anchor_t klibSceHmd2Anchor_1000 = {0x136686, "Not Initialized"};
static const export_sig_t klibSceVrTracker2Exports_1000[] = {
  {"sceVrTracker2QueryMemory", 0xe0},
  {"sceVrTracker2Initialize", 0x230},
  {"sceVrTracker2RegisterDevice", 0x11a0},
  {"sceVrTracker2GetResult", 0x2880},
  {"sceVrTracker2UnregisterDevice", 0x13a0},
  {"sceVrTracker2Finalize", 0x1100},
};
static const export_anchor_t klibSceVrTracker2Anchor_1000 = {0x11aa7d, "MININLIERS-FOR-MULTICAMSTRICTGRAVITYBOOT"};
static const export_sig_t klibSceHmd2Exports_900[] = {
  {"sceHmd2GazeGetResult", 0x35ec0},
  {"sceHmd2InternalGazeStart", 0x31870},
  {"sceHmd2InternalGazeStop", 0x31890},
  {"sceHmd2Initialize", 0x2a310},
  {"sceHmd2Open", 0x2a3d0},
  {"sceHmd2GetDeviceInformation", 0x2a820},
  {"sceHmd2GetFieldOfViewWithoutHandle", 0x275b0},
  {"sceHmd2ReprojectionQueryBufferSizeAlign", 0x215a0},
  {"sceHmd2ReprojectionQueryDisplayBufferSizeAlign", 0x21620},
  {"sceHmd2ReprojectionInitialize", 0x216c0},
  {"sceHmd2ReprojectionEnableVrMode", 0x21ba0},
  {"sceHmd2ReprojectionDisableVrMode", 0x21c30},
  {"sceHmd2ReprojectionBeginFrame", 0x21d80},
  {"sceHmd2ReprojectionGetPredictedDisplayTime", 0x21d90},
  {"sceHmd2ReprojectionSetParam", 0x21dc0},
  {"sceHmd2ReprojectionSetRenderConfig", 0x21de0},
  {"sceHmd2ReprojectionGetMirroringWorkMemorySizeAlign", 0x21e60},
  {"sceHmd2ReprojectionGetMirroringDisplayBufferSizeAlign", 0x21e70},
  {"sceHmd2ReprojectionSetMirroringOption", 0x21f70},
  {"sceHmd2ReprojectionEnableMirroring", 0x21e80},
  {"sceHmd2ReprojectionDisableMirroring", 0x21f00},
  {"sceHmd2ReprojectionTerminate", 0x21a90},
  {"sceHmd2Close", 0x2a570},
  {"sceHmd2Terminate", 0x2a3a0},
  {"sceHmd2SetVibration", 0x2aa90},
};
static const export_anchor_t klibSceHmd2Anchor_900 = {0x13b4e2, "Not Initialized"};
static const export_sig_t klibSceVrTracker2Exports_900[] = {
  {"sceVrTracker2QueryMemory", 0xe0},
  {"sceVrTracker2Initialize", 0x220},
  {"sceVrTracker2RegisterDevice", 0x1170},
  {"sceVrTracker2GetResult", 0x2870},
  {"sceVrTracker2UnregisterDevice", 0x1380},
  {"sceVrTracker2Finalize", 0x10e0},
};
static const export_anchor_t klibSceVrTracker2Anchor_900 = {0x115a3d, "MININLIERS-FOR-MULTICAMSTRICTGRAVITYBOOT"};
static const export_sig_t klibSceHmd2Exports_840[] = {
  {"sceHmd2GazeGetResult", 0x34950},
  {"sceHmd2InternalGazeStart", 0x30a60},
  {"sceHmd2InternalGazeStop", 0x30a80},
  {"sceHmd2Initialize", 0x29a30},
  {"sceHmd2Open", 0x29af0},
  {"sceHmd2GetDeviceInformation", 0x29f40},
  {"sceHmd2GetFieldOfViewWithoutHandle", 0x26d00},
  {"sceHmd2ReprojectionQueryBufferSizeAlign", 0x21060},
  {"sceHmd2ReprojectionQueryDisplayBufferSizeAlign", 0x210e0},
  {"sceHmd2ReprojectionInitialize", 0x21180},
  {"sceHmd2ReprojectionEnableVrMode", 0x21650},
  {"sceHmd2ReprojectionDisableVrMode", 0x216e0},
  {"sceHmd2ReprojectionBeginFrame", 0x21810},
  {"sceHmd2ReprojectionGetPredictedDisplayTime", 0x21820},
  {"sceHmd2ReprojectionSetParam", 0x21850},
  {"sceHmd2ReprojectionSetRenderConfig", 0x21870},
  {"sceHmd2ReprojectionGetMirroringWorkMemorySizeAlign", 0x21890},
  {"sceHmd2ReprojectionGetMirroringDisplayBufferSizeAlign", 0x218a0},
  {"sceHmd2ReprojectionSetMirroringOption", 0x219a0},
  {"sceHmd2ReprojectionEnableMirroring", 0x218b0},
  {"sceHmd2ReprojectionDisableMirroring", 0x21930},
  {"sceHmd2ReprojectionTerminate", 0x21540},
  {"sceHmd2Close", 0x29c90},
  {"sceHmd2Terminate", 0x29ac0},
  {"sceHmd2SetVibration", 0x2a1b0},
};
static const export_anchor_t klibSceHmd2Anchor_840 = {0x13ae30, "warped depth mip chain R"};
static const export_sig_t klibSceVrTracker2Exports_840[] = {
  {"sceVrTracker2QueryMemory", 0xe0},
  {"sceVrTracker2Initialize", 0x220},
  {"sceVrTracker2RegisterDevice", 0x1170},
  {"sceVrTracker2GetResult", 0x2880},
  {"sceVrTracker2UnregisterDevice", 0x1390},
  {"sceVrTracker2Finalize", 0x10e0},
};
static const export_anchor_t klibSceVrTracker2Anchor_840 = {0x115421, "SceVrtMtxDepthMapWork"};
static const export_sig_t klibSceHmd2Exports_761[] = {
  {"sceHmd2GazeGetResult", 0x2e0a0},
  {"sceHmd2InternalGazeStart", 0x29b50},
  {"sceHmd2InternalGazeStop", 0x29b70},
  {"sceHmd2Initialize", 0x22f60},
  {"sceHmd2Open", 0x23020},
  {"sceHmd2GetDeviceInformation", 0x23470},
  {"sceHmd2GetFieldOfViewWithoutHandle", 0x20300},
  {"sceHmd2ReprojectionQueryBufferSizeAlign", 0x1ea90},
  {"sceHmd2ReprojectionQueryDisplayBufferSizeAlign", 0x1eb10},
  {"sceHmd2ReprojectionInitialize", 0x1eba0},
  {"sceHmd2ReprojectionEnableVrMode", 0x1f060},
  {"sceHmd2ReprojectionDisableVrMode", 0x1f0f0},
  {"sceHmd2ReprojectionBeginFrame", 0x1f220},
  {"sceHmd2ReprojectionGetPredictedDisplayTime", 0x1f230},
  {"sceHmd2ReprojectionSetParam", 0x1f260},
  {"sceHmd2ReprojectionSetRenderConfig", 0x1f280},
  {"sceHmd2ReprojectionGetMirroringWorkMemorySizeAlign", 0x1f2a0},
  {"sceHmd2ReprojectionGetMirroringDisplayBufferSizeAlign", 0x1f2b0},
  {"sceHmd2ReprojectionSetMirroringOption", 0x1f3b0},
  {"sceHmd2ReprojectionEnableMirroring", 0x1f2c0},
  {"sceHmd2ReprojectionDisableMirroring", 0x1f340},
  {"sceHmd2ReprojectionTerminate", 0x1ef50},
  {"sceHmd2Close", 0x231c0},
  {"sceHmd2Terminate", 0x22ff0},
  {"sceHmd2SetVibration", 0x236e0},
};
static const export_anchor_t klibSceHmd2Anchor_761 = {0x1306c3, "Awarped depth mip chain R"};
static const export_sig_t klibSceVrTracker2Exports_761[] = {
  {"sceVrTracker2QueryMemory", 0xe0},
  {"sceVrTracker2Initialize", 0x230},
  {"sceVrTracker2RegisterDevice", 0xbf0},
  {"sceVrTracker2GetResult", 0x22f0},
  {"sceVrTracker2UnregisterDevice", 0xe00},
  {"sceVrTracker2Finalize", 0xb60},
};
static const export_anchor_t klibSceVrTracker2Anchor_761 = {0x116779, "SceVrtMtxDepthMapWork"};
static const export_sig_t klibSceHmd2Exports_650[] = {
  {"sceHmd2GazeGetResult", 0x2edd0},
  {"sceHmd2InternalGazeStart", 0x2b440},
  {"sceHmd2InternalGazeStop", 0x2b460},
  {"sceHmd2Initialize", 0x248d0},
  {"sceHmd2Open", 0x24990},
  {"sceHmd2GetDeviceInformation", 0x24d80},
  {"sceHmd2GetFieldOfViewWithoutHandle", 0x21c40},
  {"sceHmd2ReprojectionQueryBufferSizeAlign", 0x1fd70},
  {"sceHmd2ReprojectionQueryDisplayBufferSizeAlign", 0x1fdf0},
  {"sceHmd2ReprojectionInitialize", 0x1fe80},
  {"sceHmd2ReprojectionEnableVrMode", 0x20340},
  {"sceHmd2ReprojectionDisableVrMode", 0x203d0},
  {"sceHmd2ReprojectionBeginFrame", 0x204d0},
  {"sceHmd2ReprojectionGetPredictedDisplayTime", 0x204e0},
  {"sceHmd2ReprojectionSetParam", 0x20510},
  {"sceHmd2ReprojectionSetRenderConfig", 0x20530},
  {"sceHmd2ReprojectionGetMirroringWorkMemorySizeAlign", 0x20550},
  {"sceHmd2ReprojectionGetMirroringDisplayBufferSizeAlign", 0x20560},
  {"sceHmd2ReprojectionSetMirroringOption", 0x20660},
  {"sceHmd2ReprojectionEnableMirroring", 0x20570},
  {"sceHmd2ReprojectionDisableMirroring", 0x205f0},
  {"sceHmd2ReprojectionTerminate", 0x20230},
  {"sceHmd2Close", 0x24ae0},
  {"sceHmd2Terminate", 0x24960},
  {"sceHmd2SetVibration", 0x24fe0},
};
static const export_anchor_t klibSceHmd2Anchor_650 = {0x123e36, "SceHmd2ImageMutex"};
static const export_sig_t klibSceVrTracker2Exports_650[] = {
  {"sceVrTracker2QueryMemory", 0xe0},
  {"sceVrTracker2Initialize", 0x230},
  {"sceVrTracker2RegisterDevice", 0xc20},
  {"sceVrTracker2GetResult", 0x2300},
  {"sceVrTracker2UnregisterDevice", 0xdb0},
  {"sceVrTracker2Finalize", 0xb90},
};
static const export_anchor_t klibSceVrTracker2Anchor_650 = {0xf0034, "\x40\x0b\xf1\xff\x90\x39\x00\x00\x90\x0b\xf1\xff\xb0\x39\x00\x00", 16};
static const export_sig_t klibSceHmd2Exports_602[] = {
  {"sceHmd2GazeGetResult", 0x27b60},
  {"sceHmd2InternalGazeStart", 0x241d0},
  {"sceHmd2InternalGazeStop", 0x241f0},
  {"sceHmd2Initialize", 0x1d660},
  {"sceHmd2Open", 0x1d720},
  {"sceHmd2GetDeviceInformation", 0x1db10},
  {"sceHmd2GetFieldOfViewWithoutHandle", 0x1a9d0},
  {"sceHmd2ReprojectionQueryBufferSizeAlign", 0x18c70},
  {"sceHmd2ReprojectionQueryDisplayBufferSizeAlign", 0x18c90},
  {"sceHmd2ReprojectionInitialize", 0x18d20},
  {"sceHmd2ReprojectionEnableVrMode", 0x191e0},
  {"sceHmd2ReprojectionDisableVrMode", 0x19270},
  {"sceHmd2ReprojectionBeginFrame", 0x19370},
  {"sceHmd2ReprojectionGetPredictedDisplayTime", 0x19380},
  {"sceHmd2ReprojectionSetParam", 0x193b0},
  {"sceHmd2ReprojectionSetRenderConfig", 0x193d0},
  {"sceHmd2ReprojectionGetMirroringWorkMemorySizeAlign", 0x193f0},
  {"sceHmd2ReprojectionGetMirroringDisplayBufferSizeAlign", 0x19400},
  {"sceHmd2ReprojectionSetMirroringOption", 0x19500},
  {"sceHmd2ReprojectionEnableMirroring", 0x19410},
  {"sceHmd2ReprojectionDisableMirroring", 0x19490},
  {"sceHmd2ReprojectionTerminate", 0x190d0},
  {"sceHmd2Close", 0x1d870},
  {"sceHmd2Terminate", 0x1d6f0},
  {"sceHmd2SetVibration", 0x1dd70},
};
static const export_anchor_t klibSceHmd2Anchor_602 = {0x11b5ee, "SceHmd2ImageMutex"};
static const export_sig_t klibSceVrTracker2Exports_602[] = {
  {"sceVrTracker2QueryMemory", 0xe0},
  {"sceVrTracker2Initialize", 0x230},
  {"sceVrTracker2RegisterDevice", 0xb70},
  {"sceVrTracker2GetResult", 0x2250},
  {"sceVrTracker2UnregisterDevice", 0xd00},
  {"sceVrTracker2Finalize", 0xae0},
};
static const export_anchor_t klibSceVrTracker2Anchor_602 = {0xf0034, "\x90\x0a\xf1\xff\x90\x39\x00\x00\xe0\x0a\xf1\xff\xb0\x39\x00\x00", 16};
static const export_sig_t klibSceHmd2Exports_550[] = {
  {"sceHmd2GazeGetResult", 0x24e60},
  {"sceHmd2InternalGazeStart", 0x21690},
  {"sceHmd2InternalGazeStop", 0x216b0},
  {"sceHmd2Initialize", 0x1bf90},
  {"sceHmd2Open", 0x1c050},
  {"sceHmd2GetDeviceInformation", 0x1c3b0},
  {"sceHmd2GetFieldOfViewWithoutHandle", 0x193a0},
  {"sceHmd2ReprojectionQueryBufferSizeAlign", 0x176b0},
  {"sceHmd2ReprojectionQueryDisplayBufferSizeAlign", 0x176d0},
  {"sceHmd2ReprojectionInitialize", 0x17760},
  {"sceHmd2ReprojectionEnableVrMode", 0x17c20},
  {"sceHmd2ReprojectionDisableVrMode", 0x17cb0},
  {"sceHmd2ReprojectionBeginFrame", 0x17d90},
  {"sceHmd2ReprojectionGetPredictedDisplayTime", 0x17da0},
  {"sceHmd2ReprojectionSetParam", 0x17dd0},
  {"sceHmd2ReprojectionSetRenderConfig", 0x17df0},
  {"sceHmd2ReprojectionGetMirroringWorkMemorySizeAlign", 0x17e10},
  {"sceHmd2ReprojectionGetMirroringDisplayBufferSizeAlign", 0x17e20},
  {"sceHmd2ReprojectionSetMirroringOption", 0x17f20},
  {"sceHmd2ReprojectionEnableMirroring", 0x17e30},
  {"sceHmd2ReprojectionDisableMirroring", 0x17eb0},
  {"sceHmd2ReprojectionTerminate", 0x17b10},
  {"sceHmd2Close", 0x1c190},
  {"sceHmd2Terminate", 0x1c020},
  {"sceHmd2SetVibration", 0x1c640},
};
static const export_anchor_t klibSceHmd2Anchor_550 = {0x11685e, "SceHmd2ImageMutex"};
static const export_sig_t klibSceVrTracker2Exports_550[] = {
  {"sceVrTracker2QueryMemory", 0xe0},
  {"sceVrTracker2Initialize", 0x250},
  {"sceVrTracker2RegisterDevice", 0xba0},
  {"sceVrTracker2GetResult", 0x2280},
  {"sceVrTracker2UnregisterDevice", 0xd30},
  {"sceVrTracker2Finalize", 0xb10},
};
static const export_anchor_t klibSceVrTracker2Anchor_550 = {0xf8361, "SCALEDPOTHOLE-THRESHOLD"};
#define EXPORT_TABLE(fw, lib) {fw, k##lib##Exports_##fw, COUNT(k##lib##Exports_##fw), &k##lib##Anchor_##fw}
/* libSceVrHand (hand tracking), one table per build, read from the builds themselves
 * (tests/fw/test_firmware.py rebuilds each from a dump and compares). 1360: 13.00, 13.20, 13.40,
 * 13.42, 13.60 (PS5VR 10-03); 1240: 12.00, 12.02, 12.20, 12.40, 12.60, 12.70 (AstroBotVR2 1.0.7);
 * 1160: 11.60 (the 1100 build's code and offsets, its read-only strings in another order); 1100: 11.00,
 * 11.40; 1000: 10.01, 10.20; 900: 9.00, 9.05, 9.40, 9.60 (its 7.6 MB build). The older builds take
 * the same InitializeParam and give the same result (26 joints of 0x60 from +0x10);
 * sceVrHandStart ignores its argument there, and 9.x's wants 80 MB of work (kHandBuilds, psvr2.c). */
static const export_sig_t klibSceVrHandExports_1360[] = {
  {"sceVrHandInitialize", 0x197c0},
  {"sceVrHandFinalize", 0x1a540},
  {"sceVrHandStart", 0x1a750},
  {"sceVrHandStop", 0x1a6c0},
  {"sceVrHandGetResult", 0x1a9a0},
};
static const export_anchor_t klibSceVrHandAnchor_1360 = {0xb84e0, "handPose_%02d"};
static const export_sig_t klibSceVrHandExports_1240[] = {
  {"sceVrHandInitialize", 0x19510},
  {"sceVrHandFinalize", 0x1a290},
  {"sceVrHandStart", 0x1a4a0},
  {"sceVrHandStop", 0x1a410},
  {"sceVrHandGetResult", 0x1a6f0},
};
static const export_anchor_t klibSceVrHandAnchor_1240 = {0xb8600, "handPose_%02d"};
static const export_sig_t klibSceVrHandExports_1160[] = {
  {"sceVrHandInitialize", 0x17750},
  {"sceVrHandFinalize", 0x18420},
  {"sceVrHandStart", 0x18620},
  {"sceVrHandStop", 0x18590},
  {"sceVrHandGetResult", 0x186e0},
};
static const export_anchor_t klibSceVrHandAnchor_1160 = {0x172fc0, "cropResizeAndRotateImg_d2.cpp"};
static const export_sig_t klibSceVrHandExports_1100[] = {
  {"sceVrHandInitialize", 0x17750},
  {"sceVrHandFinalize", 0x18420},
  {"sceVrHandStart", 0x18620},
  {"sceVrHandStop", 0x18590},
  {"sceVrHandGetResult", 0x186e0},
};
static const export_anchor_t klibSceVrHandAnchor_1100 = {0x172f86, "handPose_%02d"};
static const export_sig_t klibSceVrHandExports_1000[] = {
  {"sceVrHandInitialize", 0x180e0},
  {"sceVrHandFinalize", 0x18e90},
  {"sceVrHandStart", 0x190d0},
  {"sceVrHandStop", 0x19040},
  {"sceVrHandGetResult", 0x19190},
};
static const export_anchor_t klibSceVrHandAnchor_1000 = {0x184199, "handPose_00.bin"};
static const export_sig_t klibSceVrHandExports_900[] = {
  {"sceVrHandInitialize", 0x1ac80},
  {"sceVrHandFinalize", 0x1b960},
  {"sceVrHandStart", 0x1bba0},
  {"sceVrHandStop", 0x1bb10},
  {"sceVrHandGetResult", 0x1bc60},
};
static const export_anchor_t klibSceVrHandAnchor_900 = {0x183b30, "handPose_00.bin"};

static const export_table_t klibSceHmd2Tables[] = {
    EXPORT_TABLE(1360, libSceHmd2),
    EXPORT_TABLE(1240, libSceHmd2),
    EXPORT_TABLE(1160, libSceHmd2),
    EXPORT_TABLE(1000, libSceHmd2),
    EXPORT_TABLE(900, libSceHmd2),
    EXPORT_TABLE(840, libSceHmd2),
    EXPORT_TABLE(761, libSceHmd2),
    EXPORT_TABLE(650, libSceHmd2),
    EXPORT_TABLE(602, libSceHmd2),
    EXPORT_TABLE(550, libSceHmd2),
};
static const export_table_t klibSceVrTracker2Tables[] = {
    EXPORT_TABLE(1360, libSceVrTracker2),
    EXPORT_TABLE(1240, libSceVrTracker2),
    EXPORT_TABLE(1160, libSceVrTracker2),
    EXPORT_TABLE(1000, libSceVrTracker2),
    EXPORT_TABLE(900, libSceVrTracker2),
    EXPORT_TABLE(840, libSceVrTracker2),
    EXPORT_TABLE(761, libSceVrTracker2),
    EXPORT_TABLE(650, libSceVrTracker2),
    EXPORT_TABLE(602, libSceVrTracker2),
    EXPORT_TABLE(550, libSceVrTracker2),
};
static const export_table_t klibSceVrHandTables[] = {
    EXPORT_TABLE(1360, libSceVrHand),
    EXPORT_TABLE(1240, libSceVrHand),
    EXPORT_TABLE(1160, libSceVrHand),
    EXPORT_TABLE(1100, libSceVrHand),
    EXPORT_TABLE(1000, libSceVrHand),
    EXPORT_TABLE(900, libSceVrHand),
};
