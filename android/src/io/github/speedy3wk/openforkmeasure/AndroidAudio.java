package io.github.speedy3wk.openforkmeasure;

import android.content.Context;
import android.media.AudioDeviceCallback;
import android.media.AudioDeviceInfo;
import android.media.AudioManager;
import android.media.AudioRecordingConfiguration;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.List;

public final class AndroidAudio {
    private static final String TAG = "OFMAndroidAudio";
    private final AudioManager manager;
    private final AudioDeviceCallback deviceCallback;
    private final AudioManager.AudioRecordingCallback recordingCallback;
    private volatile List<AudioRecordingConfiguration> recordings = new ArrayList<>();
    private long nativeHandle;

    private static native void nativeDevicesChanged(long handle);

    public AndroidAudio(Context context, long handle) {
        manager = context.getSystemService(AudioManager.class);
        if (manager == null)
            throw new IllegalStateException("Android audio manager is unavailable.");
        nativeHandle = handle;
        Handler handler = new Handler(Looper.getMainLooper());
        deviceCallback = new AudioDeviceCallback() {
            @Override
            public void onAudioDevicesAdded(AudioDeviceInfo[] devices) {
                notifyDevicesChanged();
            }

            @Override
            public void onAudioDevicesRemoved(AudioDeviceInfo[] devices) {
                notifyDevicesChanged();
            }
        };
        recordingCallback = new AudioManager.AudioRecordingCallback() {
            @Override
            public void onRecordingConfigChanged(List<AudioRecordingConfiguration> configurations) {
                recordings = new ArrayList<>(configurations);
            }
        };
        recordings = new ArrayList<>(manager.getActiveRecordingConfigurations());
        manager.registerAudioDeviceCallback(deviceCallback, handler);
        manager.registerAudioRecordingCallback(recordingCallback, handler);
    }

    private synchronized void notifyDevicesChanged() {
        if (nativeHandle != 0)
            nativeDevicesChanged(nativeHandle);
    }

    public synchronized void close() {
        nativeHandle = 0;
        manager.unregisterAudioDeviceCallback(deviceCallback);
        manager.unregisterAudioRecordingCallback(recordingCallback);
    }

    private static boolean isSystemOnlyType(int type) {
        switch (type) {
            case AudioDeviceInfo.TYPE_TELEPHONY:
            case AudioDeviceInfo.TYPE_FM_TUNER:
            case AudioDeviceInfo.TYPE_TV_TUNER:
            case AudioDeviceInfo.TYPE_REMOTE_SUBMIX:
            case AudioDeviceInfo.TYPE_BUS:
            case 28: // AudioDeviceInfo.TYPE_ECHO_REFERENCE (@SystemApi)
                return true;
            default:
                return false;
        }
    }

    private static String typeLabel(int type, boolean isInput) {
        switch (type) {
            case AudioDeviceInfo.TYPE_BUILTIN_MIC:
                return "Built-in Microphone";
            case AudioDeviceInfo.TYPE_BUILTIN_SPEAKER:
                return "Built-in Speaker";
            case AudioDeviceInfo.TYPE_BUILTIN_EARPIECE:
                return "Built-in Earpiece";
            case AudioDeviceInfo.TYPE_WIRED_HEADSET:
                return "Wired Headset";
            case AudioDeviceInfo.TYPE_WIRED_HEADPHONES:
                return "Wired Headphones";
            case AudioDeviceInfo.TYPE_LINE_ANALOG:
                return "Analog Line";
            case AudioDeviceInfo.TYPE_LINE_DIGITAL:
                return "Digital Line";
            case AudioDeviceInfo.TYPE_BLUETOOTH_SCO:
                return "Bluetooth SCO";
            case AudioDeviceInfo.TYPE_BLUETOOTH_A2DP:
                return "Bluetooth A2DP";
            case AudioDeviceInfo.TYPE_HDMI:
            case AudioDeviceInfo.TYPE_HDMI_ARC:
                return "HDMI";
            case AudioDeviceInfo.TYPE_USB_DEVICE:
            case AudioDeviceInfo.TYPE_USB_ACCESSORY:
            case AudioDeviceInfo.TYPE_USB_HEADSET:
                return "USB Audio";
            default:
                return isInput ? "Audio Input" : "Audio Output";
        }
    }

    private static String displayName(AudioDeviceInfo device) {
        int type = device.getType();
        String label = typeLabel(type, device.isSource());
        switch (type) {
            case AudioDeviceInfo.TYPE_BUILTIN_MIC:
            case AudioDeviceInfo.TYPE_BUILTIN_SPEAKER:
            case AudioDeviceInfo.TYPE_BUILTIN_EARPIECE:
                return label;
            default:
                break;
        }
        CharSequence product = device.getProductName();
        String productName = product == null ? "" : product.toString().trim();
        return productName.isEmpty() ? label : productName;
    }

    public String devices() {
        JSONArray result = new JSONArray();
        try {
            for (AudioDeviceInfo device : manager.getDevices(AudioManager.GET_DEVICES_ALL)) {
                if (isSystemOnlyType(device.getType()))
                    continue;
                int channels = 0;
                for (int count : device.getChannelCounts())
                    channels = Math.max(channels, Math.min(count, 64));
                if (channels == 0)
                    channels = device.isSource() ? 1 : 2;
                int sampleRate = 0;
                for (int rate : device.getSampleRates()) {
                    if (rate == 48000) {
                        sampleRate = rate;
                        break;
                    }
                    if (sampleRate == 0 && rate > 0)
                        sampleRate = rate;
                }
                if (sampleRate == 0) {
                    String property = manager.getProperty(AudioManager.PROPERTY_OUTPUT_SAMPLE_RATE);
                    if (property != null) {
                        try {
                            sampleRate = Integer.parseInt(property);
                        } catch (NumberFormatException error) {
                            Log.w(TAG, "Invalid system audio sample rate: " + property, error);
                        }
                    }
                }
                if (sampleRate <= 0)
                    sampleRate = 48000;
                JSONObject entry = new JSONObject();
                entry.put("id", device.getId());
                entry.put("name", displayName(device));
                entry.put("type", device.getType());
                entry.put("input", device.isSource());
                entry.put("output", device.isSink());
                entry.put("channels", channels);
                entry.put("sampleRate", sampleRate);
                result.put(entry);
            }
        } catch (JSONException error) {
            throw new IllegalStateException("Cannot describe the Android audio devices.", error);
        }
        return result.toString();
    }

    public boolean supportsUnprocessed() {
        return "true".equalsIgnoreCase(
                manager.getProperty(AudioManager.PROPERTY_SUPPORT_AUDIO_SOURCE_UNPROCESSED));
    }

    // 0: session not yet reported; 1: receiving input; 2: silenced by Android.
    public int recordingStatus(int sessionId) {
        for (AudioRecordingConfiguration configuration : recordings) {
            if (configuration.getClientAudioSessionId() == sessionId)
                return configuration.isClientSilenced() ? 2 : 1;
        }
        return 0;
    }
}
