// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 theghostonline
package com.ghostvr.android;

import java.util.Map;
import java.util.Set;
import java.util.concurrent.ConcurrentHashMap;

/** Called by everything quest/android/FillAndroid.java adds to Venture's framework. */
public final class Absent {
    private Absent() {}
    private static final int MOST = 400;
    private static final Set<String> named = ConcurrentHashMap.newKeySet();

    /** Names each Android call that has no implementation in Venture's log, once, so a player's log says what a game wanted. */
    public static void call(String what) {
        if (named.size() >= MOST || !named.add(what)) return;
        try {
            android.util.Log.w("ghostvr", "Android call with no implementation: " + what);
        } catch (Throwable early) {
            // before Venture's log is up (a class initialised while the JVM starts): nothing to write to
        }
    }

    // Android 12L's SystemServiceRegistry, for the managers Venture has no class for and every Android device has.
    // Ones a device only has with the hardware or feature (print, midi, companiondevice, wifiaware, wifirtt, euicc,
    // tv_input, telephony_ims) stay null, as they are without it.
    private static final Map<String, String> MANAGERS = Map.ofEntries(
        Map.entry("account", "android.accounts.AccountManager"),
        Map.entry("appops", "android.app.AppOpsManager"),
        Map.entry("blob_store", "android.app.blob.BlobStoreManager"),
        Map.entry("bugreport", "android.os.BugreportManager"),
        Map.entry("carrier_config", "android.telephony.CarrierConfigManager"),
        Map.entry("connectivity_diagnostics", "android.net.ConnectivityDiagnosticsManager"),
        Map.entry("consumer_ir", "android.hardware.ConsumerIrManager"),
        Map.entry("crossprofileapps", "android.content.pm.CrossProfileApps"),
        Map.entry("display_hash", "android.view.displayhash.DisplayHashManager"),
        Map.entry("domain_verification", "android.content.pm.verify.domain.DomainVerificationManager"),
        Map.entry("dropbox", "android.os.DropBoxManager"),
        Map.entry("file_integrity", "android.security.FileIntegrityManager"),
        Map.entry("hardware_properties", "android.os.HardwarePropertiesManager"),
        Map.entry("ipsec", "android.net.IpSecManager"),
        Map.entry("launcherapps", "android.content.pm.LauncherApps"),
        Map.entry("media_communication", "android.media.MediaCommunicationManager"),
        Map.entry("media_metrics", "android.media.metrics.MediaMetricsManager"),
        Map.entry("media_projection", "android.media.projection.MediaProjectionManager"),
        Map.entry("media_session", "android.media.session.MediaSessionManager"),
        Map.entry("netstats", "android.app.usage.NetworkStatsManager"),
        Map.entry("nfc", "android.nfc.NfcManager"),
        Map.entry("people", "android.app.people.PeopleManager"),
        Map.entry("performance_hint", "android.os.PerformanceHintManager"),
        Map.entry("restrictions", "android.content.RestrictionsManager"),
        Map.entry("role", "android.app.role.RoleManager"),
        Map.entry("search", "android.app.SearchManager"),
        Map.entry("sensor_privacy", "android.hardware.SensorPrivacyManager"),
        Map.entry("shortcut", "android.content.pm.ShortcutManager"),
        Map.entry("storagestats", "android.app.usage.StorageStatsManager"),
        Map.entry("systemhealth", "android.os.health.SystemHealthManager"),
        Map.entry("telecom", "android.telecom.TelecomManager"),
        Map.entry("telephony_subscription_service", "android.telephony.SubscriptionManager"),
        Map.entry("textclassification", "android.view.textclassifier.TextClassificationManager"),
        Map.entry("textservices", "android.view.textservice.TextServicesManager"),
        Map.entry("usb", "android.hardware.usb.UsbManager"),
        Map.entry("vpn_management", "android.net.VpnManager"),
        Map.entry("wallpaper", "android.app.WallpaperManager"),
        Map.entry("wifip2p", "android.net.wifi.p2p.WifiP2pManager"));
    private static final Map<String, Object> made = new ConcurrentHashMap<>();

    /** Context.getSystemService(String): what Venture answers, or a manager that does nothing where it has none. */
    public static Object service(Object venture, String name) {
        if (venture != null || name == null) return venture;
        String manager = MANAGERS.get(name);
        if (manager == null) return null;
        return made.computeIfAbsent(name, n -> {
            try {
                return Class.forName(manager, true, Absent.class.getClassLoader()).getDeclaredConstructor(Absent.class).newInstance((Object) null);
            } catch (ReflectiveOperationException | LinkageError ventureHasItsOwn) {
                return null;
            }
        });
    }

    /** Context.getSystemServiceName(Class). */
    public static String service(String venture, Class<?> manager) {
        if (venture != null || manager == null) return venture;
        for (Map.Entry<String, String> e : MANAGERS.entrySet()) if (e.getValue().equals(manager.getName())) return e.getKey();
        return null;
    }
}
