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

    public String devices() {
        JSONArray result = new JSONArray();
        try {
            for (AudioDeviceInfo device : manager.getDevices(AudioManager.GET_DEVICES_ALL)) {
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
                CharSequence product = device.getProductName();
                JSONObject entry = new JSONObject();
                entry.put("id", device.getId());
                entry.put("name", product == null ? "" : product.toString());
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
