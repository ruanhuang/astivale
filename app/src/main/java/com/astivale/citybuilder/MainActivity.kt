package com.astivale.citybuilder

import com.google.androidgamesdk.GameActivity

/**
 * Phase 0 P6 shell: GameActivity hosts the native engine in
 * libastivale.so. Compose HUD/menu layers arrive with the vertical
 * slice; no simulation logic lives in Kotlin.
 */
class MainActivity : GameActivity() {
    companion object {
        init {
            System.loadLibrary("astivale")
        }
    }
}
