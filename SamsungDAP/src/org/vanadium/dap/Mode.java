/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.vanadium.dap;

/** The profiles of the Dolby library, in the order of the page. */
enum Mode {
    AUTO("auto", R.string.mode_auto, 0),
    GAME("game", R.string.mode_game, 4),
    GAME_1("game_1", R.string.mode_game_1, 6),
    GAME_2("game_2", R.string.mode_game_2, 7),
    MOVIE("movie", R.string.mode_movie, 1),
    MUSIC("music", R.string.mode_music, 2),
    NONE("none", R.string.mode_none, 5),
    SPATIAL("spatial", R.string.mode_spatial, 8),
    VOICE("voice", R.string.mode_voice, 3);

    /** The key of its preference, also stored as the user's choice. */
    final String key;
    final int label;
    final int profile;

    Mode(String key, int label, int profile) {
        this.key = key;
        this.label = label;
        this.profile = profile;
    }

    static Mode fromKey(String key) {
        for (Mode mode : values()) {
            if (mode.key.equals(key)) {
                return mode;
            }
        }
        return AUTO;
    }
}
