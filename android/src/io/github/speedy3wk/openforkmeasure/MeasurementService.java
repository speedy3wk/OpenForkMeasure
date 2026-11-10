package io.github.speedy3wk.openforkmeasure;

import android.Manifest;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.ServiceInfo;
import android.os.Build;
import android.os.PowerManager;
import android.util.Log;

import org.qtproject.qt.android.bindings.QtService;

public final class MeasurementService extends QtService {
    private static final String TAG = "OFMMeasurementService";
    private static final String CHANNEL = "measurement-audio";
    private static final int NOTIFICATION_ID = 101;
    private static MeasurementService instance;

    private PowerManager.WakeLock wakeLock;
    private int captureCount;

    public static String start(Context context) {
        if (context == null)
            return "The Android application context is unavailable.";
        if (context.checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED)
            return "Microphone permission is required before starting the measurement service.";
        try {
            ComponentName started = context.startForegroundService(new Intent(context, MeasurementService.class));
            return started == null ? "Android refused to start the measurement service." : "";
        } catch (SecurityException | IllegalStateException error) {
            Log.e(TAG, "Cannot start the foreground measurement service", error);
            return "Cannot start the foreground measurement service: " + error.getMessage();
        }
    }

    public static synchronized boolean stop() {
        if (instance == null)
            return false;
        instance.stopSelf();
        return true;
    }

    private String text(int resourceId) {
        return getString(resourceId);
    }

    @Override
    public void onCreate() {
        NotificationManager notifications = getSystemService(NotificationManager.class);
        notifications.createNotificationChannel(new NotificationChannel(
                CHANNEL, text(R.string.measurement_service_channel), NotificationManager.IMPORTANCE_LOW));
        Intent launch = getPackageManager().getLaunchIntentForPackage(getPackageName());
        PendingIntent open = launch == null ? null : PendingIntent.getActivity(
                this, 0, launch, PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_IMMUTABLE);
        Notification.Builder builder = new Notification.Builder(this, CHANNEL)
                .setSmallIcon(android.R.drawable.ic_btn_speak_now)
                .setContentTitle(text(R.string.measurement_service_title))
                .setContentText(text(R.string.measurement_service_text))
                .setOngoing(true);
        if (open != null)
            builder.setContentIntent(open);
        if (Build.VERSION.SDK_INT >= 29)
            startForeground(NOTIFICATION_ID, builder.build(), ServiceInfo.FOREGROUND_SERVICE_TYPE_MICROPHONE);
        else
            startForeground(NOTIFICATION_ID, builder.build());
        synchronized (MeasurementService.class) {
            instance = this;
        }
        super.onCreate();
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        super.onStartCommand(intent, flags, startId);
        return START_NOT_STICKY;
    }

    public static synchronized boolean retainCapture() {
        if (instance == null) {
            Log.e(TAG, "The foreground service is not running.");
            return false;
        }
        if (instance.captureCount == 0) {
            PowerManager power = instance.getSystemService(PowerManager.class);
            if (power == null) {
                Log.e(TAG, "The Android power manager is unavailable.");
                return false;
            }
            instance.wakeLock = power.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK,
                                                   "OpenForkMeasure:measurement");
            instance.wakeLock.setReferenceCounted(false);
            instance.wakeLock.acquire();
        }
        ++instance.captureCount;
        return true;
    }

    public static synchronized void releaseCapture() {
        if (instance == null || instance.captureCount == 0) {
            Log.e(TAG, "A measurement wake lock was released without an active capture.");
            return;
        }
        if (--instance.captureCount == 0 && instance.wakeLock != null) {
            if (instance.wakeLock.isHeld())
                instance.wakeLock.release();
            instance.wakeLock = null;
        }
    }

    @Override
    public void onDestroy() {
        synchronized (MeasurementService.class) {
            if (wakeLock != null && wakeLock.isHeld())
                wakeLock.release();
            wakeLock = null;
            captureCount = 0;
            instance = null;
        }
        super.onDestroy();
    }
}
