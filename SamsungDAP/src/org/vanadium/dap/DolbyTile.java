/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.vanadium.dap;

import android.service.quicksettings.Tile;
import android.service.quicksettings.TileService;

/** Turns the chosen mode on and off. A long press opens the list of modes. */
public final class DolbyTile extends TileService {
    @Override
    public void onStartListening() {
        update();
    }

    @Override
    public void onClick() {
        final DolbyApp app = DolbyApp.get(this);
        app.setEnabled(!app.isEnabled());
        update();
    }

    private void update() {
        final Tile tile = getQsTile();
        if (tile == null) {
            return;
        }
        final DolbyApp app = DolbyApp.get(this);
        tile.setState(app.isEnabled() ? Tile.STATE_ACTIVE : Tile.STATE_INACTIVE);
        tile.setSubtitle(getString(app.getMode().label));
        tile.updateTile();
    }
}
