/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.vanadium.dap;

import android.service.quicksettings.Tile;
import android.service.quicksettings.TileService;

/** Turns Samsung's tuning of the speakers on and off. */
public final class SoundBoosterTile extends TileService {
    @Override
    public void onStartListening() {
        update();
    }

    @Override
    public void onClick() {
        final DolbyApp app = DolbyApp.get(this);
        app.setSoundBoosterEnabled(!app.isSoundBoosterEnabled());
        update();
    }

    private void update() {
        final Tile tile = getQsTile();
        if (tile == null) {
            return;
        }
        tile.setState(DolbyApp.get(this).isSoundBoosterEnabled()
                ? Tile.STATE_ACTIVE : Tile.STATE_INACTIVE);
        tile.updateTile();
    }
}
