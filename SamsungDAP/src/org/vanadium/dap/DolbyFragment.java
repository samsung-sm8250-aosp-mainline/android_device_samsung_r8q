/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.vanadium.dap;

import android.content.SharedPreferences;
import android.os.Bundle;

import androidx.preference.SwitchPreferenceCompat;

import com.android.settingslib.widget.MainSwitchPreference;
import com.android.settingslib.widget.SelectorWithWidgetPreference;
import com.android.settingslib.widget.SettingsBasePreferenceFragment;

/** The switch and the list of modes, in the sound settings. */
public final class DolbyFragment extends SettingsBasePreferenceFragment {
    // The tile changes the state while the page is visible behind the panel.
    private final SharedPreferences.OnSharedPreferenceChangeListener mListener =
            (prefs, key) -> update();

    private DolbyApp mApp;
    private MainSwitchPreference mSwitch;
    private SwitchPreferenceCompat mSoundBooster;

    @Override
    public void onCreatePreferences(Bundle savedInstanceState, String rootKey) {
        setPreferencesFromResource(R.xml.dolby_settings, rootKey);
        mApp = DolbyApp.get(requireContext());

        mSwitch = findPreference("enable");
        // Leaves the switch alone if the effect does not start.
        mSwitch.setOnPreferenceChangeListener((preference, enabled) ->
                mApp.setEnabled((Boolean) enabled));
        for (Mode mode : Mode.values()) {
            findPreference(mode.key).setOnPreferenceClickListener(preference -> {
                mApp.setMode(mode);
                return true;
            });
        }

        mSoundBooster = findPreference("soundbooster");
        mSoundBooster.setOnPreferenceChangeListener((preference, enabled) -> {
            mApp.setSoundBoosterEnabled((Boolean) enabled);
            return true;
        });
    }

    @Override
    public void onStart() {
        super.onStart();
        mApp.addListener(mListener);
        update();
    }

    @Override
    public void onStop() {
        mApp.removeListener(mListener);
        super.onStop();
    }

    private void update() {
        mSwitch.setChecked(mApp.isEnabled());
        for (Mode mode : Mode.values()) {
            final SelectorWithWidgetPreference preference = findPreference(mode.key);
            preference.setChecked(mode == mApp.getMode());
        }
        mSoundBooster.setChecked(mApp.isSoundBoosterEnabled());
    }
}
