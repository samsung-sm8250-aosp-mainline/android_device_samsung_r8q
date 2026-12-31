/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.vanadium.dap;

import android.media.audiofx.AudioEffect;

import java.util.UUID;

/** Dolby Atmos on the output mix. */
final class DolbyEffect extends AudioEffect {
    private static final UUID TYPE = UUID.fromString("46d279d9-9be7-453d-9d7c-ef937f675587");

    private static final int PARAM_PROFILE = 0;
    private static final int PARAM_ENABLE = 19;
    /** Not of the library, see dolby/bridge/effect.c. */
    private static final int PARAM_VOLUME = 0x766f6c75;

    DolbyEffect() {
        super(TYPE, EFFECT_TYPE_NULL, 0 /* priority */, 0 /* the output mix */);
    }

    void apply(Mode mode) {
        checkStatus(setEnabled(true));
        checkStatus(setParameter(PARAM_ENABLE, 1));
        checkStatus(setParameter(PARAM_PROFILE, mode.profile));
    }

    /** Tells by how much Android lowers the music before Dolby gets it, from 0 to 1. */
    void setVolume(float volume) {
        checkStatus(setParameter(PARAM_VOLUME, Float.floatToRawIntBits(volume)));
    }
}
