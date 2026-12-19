package com.lithos.sandbox;

import org.libsdl.app.SDLActivity;

/**
 * Landscape fullscreen SDL3 host Activity for Lithos Lite (CPU thread-pool backend).
 * SDL3 Java classes are bundled automatically from SDL3's FetchContent android-project source.
 */
public class LithosActivity extends SDLActivity {
    @Override
    protected String[] getLibraries() {
        return new String[] {
            "SDL3",
            "main"
        };
    }
}
