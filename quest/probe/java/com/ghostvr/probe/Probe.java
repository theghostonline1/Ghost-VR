// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
package com.ghostvr.probe;

import android.app.AppOpsManager;
import android.app.NativeActivity;
import android.content.Context;
import android.hardware.SensorPrivacyManager;
import android.hardware.camera2.CameraManager;
import android.hardware.display.DisplayManager;
import android.hardware.usb.UsbDevice;
import android.hardware.usb.UsbManager;
import android.media.session.MediaSession;
import android.media.session.PlaybackState;
import android.net.VpnService;
import android.os.Bundle;
import android.os.PerformanceHintManager;
import android.telephony.CarrierConfigManager;
import android.util.Log;
import java.util.Map;

/** A Quest app that starts the way The Thrill of the Fight 2 does (Discord 12-16): its activity registers a
 * CameraManager.AvailabilityCallback before anything is drawn, and stopped with NoClassDefFoundError:
 * android/hardware/camera2/CameraManager$AvailabilityCallback. Then Khronos's hello_xr, native ARM64 and Vulkan,
 * draws its cubes. The other steps use Android classes no Venture has, the way game SDKs do, one line each in the
 * log: "probe: <step> ok" or what it threw. */
public final class Probe extends NativeActivity {
    private static final String TAG = "probe";

    /** A listener as a field of its own class, the way an SDK has it: loading Probe alone doesn't need it. */
    private static final class Cameras extends CameraManager.AvailabilityCallback {
        int seen;
        @Override public void onCameraAvailable(String id) { super.onCameraAvailable(id); seen++; }
        @Override public void onCameraUnavailable(String id) { super.onCameraUnavailable(id); seen--; }
    }

    private void step(String name, Runnable run) {
        try {
            run.run();
            Log.i(TAG, "probe: " + name + " ok");
        } catch (Throwable t) {
            Log.e(TAG, "probe: " + name + " FAILED " + t);
        }
    }

    /** The files a port asks the player for (Port0r's Virtua Cop, report 647): from Java, then from its ARM code. */
    private void storage() {
        java.io.File folder = new java.io.File(android.os.Environment.getExternalStorageDirectory(), "Download");
        String[] names = folder.list();
        Log.i(TAG, "probe: storage java " + folder + " lists " + (names == null ? "nothing" : String.join(" ", names)));
        for (String path : new String[] {"/sdcard/Download/vcop.zip", "/storage/emulated/0/Download/vcop.zip", "/sdcard/Port/base/a.pk3"}) {
            String read;
            try (java.io.BufferedReader in = new java.io.BufferedReader(new java.io.FileReader(path))) { read = in.readLine(); }
            catch (java.io.IOException e) { read = "no (" + e.getMessage() + ")"; }
            Log.i(TAG, "probe: storage java " + path + " = " + read);
        }
        System.loadLibrary("probe");
        for (String line : nativeStorage().split("\n")) Log.i(TAG, "probe: storage native " + line);
    }

    private static native String nativeStorage();

    @Override protected void onCreate(Bundle state) {
        Log.i(TAG, "probe: onCreate");
        if (!getIntent().getBooleanExtra("skipCamera", false)) {
            CameraManager cameras = (CameraManager) getSystemService(Context.CAMERA_SERVICE);
            cameras.registerAvailabilityCallback(new Cameras(), null);   // not caught: as in the game, this ends it
            Log.i(TAG, "probe: camera callback ok");
        }
        step("usb", () -> {
            UsbManager usb = (UsbManager) getSystemService(Context.USB_SERVICE);
            for (Map.Entry<String, UsbDevice> device : usb.getDeviceList().entrySet()) Log.i(TAG, device.getKey());
        });
        step("virtual display", () -> {   // Visual Pinball's VR menu
            DisplayManager displays = (DisplayManager) getSystemService(Context.DISPLAY_SERVICE);
            displays.createVirtualDisplay("probe", 640, 360, 160, null, 0).getDisplay().getDisplayId();
        });
        step("appops", () -> {
            AppOpsManager ops = getSystemService(AppOpsManager.class);
            if (ops.checkOpNoThrow(AppOpsManager.OPSTR_GET_USAGE_STATS, 1, getPackageName()) != AppOpsManager.MODE_ALLOWED) throw new IllegalStateException("not allowed");
        });
        step("media session", () -> {
            MediaSession session = new MediaSession(this, "probe");
            session.setPlaybackState(new PlaybackState.Builder().setState(PlaybackState.STATE_PLAYING, 0, 1).setActions(PlaybackState.ACTION_PLAY).build());
            session.setActive(true);
            session.release();
        });
        step("sensor privacy", () -> getSystemService(SensorPrivacyManager.class).supportsSensorToggle(SensorPrivacyManager.Sensors.CAMERA));
        step("performance hint", () -> {
            PerformanceHintManager hints = getSystemService(PerformanceHintManager.class);
            PerformanceHintManager.Session session = hints.createHintSession(new int[] {1}, 1000000);
            if (session != null) session.close();
        });
        step("carrier config", () -> ((CarrierConfigManager) getSystemService(Context.CARRIER_CONFIG_SERVICE)).getConfig());
        step("vpn", () -> VpnService.prepare(this));
        step("storage", this::storage);
        step("guarded by version", () -> {
            if (android.os.Build.VERSION.SDK_INT >= 33) Newer.use(this);
        });
        super.onCreate(state);
    }
}
