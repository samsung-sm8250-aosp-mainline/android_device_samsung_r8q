/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.vanadium.dap;

import android.app.Application;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.SharedPreferences;
import android.media.AudioAttributes;
import android.media.AudioDeviceAttributes;
import android.media.AudioManager;
import android.os.SystemProperties;
import android.util.Log;

import java.util.List;

/** Keeps the effect in the state that the user chose. */
public final class DolbyApp extends Application {
    private static final String TAG = "SamsungDAP";

    private static final String KEY_ENABLED = "enabled";
    private static final String KEY_MODE = "mode";
    private static final String KEY_SOUNDBOOSTER = "soundbooster";

    /** init passes it to the kernel, also at boot. */
    private static final String PROP_SOUNDBOOSTER = "persist.sys.r8q.soundbooster";

    private static final AudioAttributes MEDIA =
            new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA).build();

    private AudioManager mAudioManager;
    private SharedPreferences mPrefs;
    private DolbyEffect mEffect;

    static DolbyApp get(Context context) {
        return (DolbyApp) context.getApplicationContext();
    }

    @Override
    public void onCreate() {
        super.onCreate();
        mPrefs = getSharedPreferences("modes", MODE_PRIVATE);
        mAudioManager = getSystemService(AudioManager.class);
        final IntentFilter filter = new IntentFilter();
        filter.addAction(AudioManager.VOLUME_CHANGED_ACTION);
        filter.addAction(AudioManager.STREAM_DEVICES_CHANGED_ACTION);
        registerReceiver(new BroadcastReceiver() {
            @Override
            public void onReceive(Context context, Intent intent) {
                if (intent.getIntExtra(AudioManager.EXTRA_VOLUME_STREAM_TYPE, -1)
                        == AudioManager.STREAM_MUSIC) {
                    updateVolume();
                }
            }
        }, filter, Context.RECEIVER_NOT_EXPORTED);
        // A restart of the audio server takes the effect with it.
        mAudioManager.setAudioServerStateCallback(getMainExecutor(),
                new AudioManager.AudioServerStateCallback() {
                    @Override
                    public void onAudioServerUp() {
                        release();
                        apply();
                    }
                });
        apply();
    }

    void addListener(SharedPreferences.OnSharedPreferenceChangeListener listener) {
        mPrefs.registerOnSharedPreferenceChangeListener(listener);
    }

    void removeListener(SharedPreferences.OnSharedPreferenceChangeListener listener) {
        mPrefs.unregisterOnSharedPreferenceChangeListener(listener);
    }

    boolean isEnabled() {
        return mPrefs.getBoolean(KEY_ENABLED, false);
    }

    /** Returns whether the effect is in the requested state. */
    boolean setEnabled(boolean enabled) {
        mPrefs.edit().putBoolean(KEY_ENABLED, enabled).apply();
        if (!apply()) {
            mPrefs.edit().putBoolean(KEY_ENABLED, false).apply();
            return false;
        }
        return true;
    }

    Mode getMode() {
        return Mode.fromKey(mPrefs.getString(KEY_MODE, null));
    }

    void setMode(Mode mode) {
        mPrefs.edit().putString(KEY_MODE, mode.key).apply();
        apply();
    }

    /** Samsung's tuning of the speakers runs in the audio DSP, apart from Dolby. */
    boolean isSoundBoosterEnabled() {
        return SystemProperties.getBoolean(PROP_SOUNDBOOSTER, true);
    }

    void setSoundBoosterEnabled(boolean enabled) {
        SystemProperties.set(PROP_SOUNDBOOSTER, enabled ? "1" : "0");
        // Only to tell the listeners.
        mPrefs.edit().putBoolean(KEY_SOUNDBOOSTER, enabled).apply();
    }

    private boolean apply() {
        // "Off" leaves no effect behind, so that it costs nothing.
        if (!isEnabled()) {
            release();
            return true;
        }
        final Mode mode = getMode();
        if (mode == Mode.NONE) {
            // Only a new effect takes this profile. An old one keeps what it had.
            release();
        }
        try {
            if (mEffect == null) {
                mEffect = new DolbyEffect();
            }
            mEffect.setVolume(getVolume());
            mEffect.apply(mode);
            return true;
        } catch (RuntimeException e) {
            Log.e(TAG, "Cannot apply " + mode, e);
            release();
            return false;
        }
    }

    private void updateVolume() {
        if (mEffect == null) {
            return;
        }
        try {
            mEffect.setVolume(getVolume());
        } catch (RuntimeException e) {
            // The audio server went away; its return creates a new effect.
            Log.w(TAG, "Cannot tell the volume", e);
        }
    }

    /** Returns the gain that Android applies to music, from 0 to 1. */
    private float getVolume() {
        final List<AudioDeviceAttributes> devices = mAudioManager.getDevicesForAttributes(MEDIA);
        if (devices.isEmpty()) {
            return 1;
        }
        final AudioDeviceAttributes device = devices.get(0);
        if (mAudioManager.getDeviceVolumeBehavior(device)
                != AudioManager.DEVICE_VOLUME_BEHAVIOR_VARIABLE) {
            // The device has its own volume, like most Bluetooth headphones.
            return 1;
        }
        final float db = mAudioManager.getStreamVolumeDb(AudioManager.STREAM_MUSIC,
                mAudioManager.getStreamVolume(AudioManager.STREAM_MUSIC), device.getType());
        return (float) Math.pow(10, db / 20);
    }

    private void release() {
        if (mEffect != null) {
            mEffect.release();
            mEffect = null;
        }
    }
}
