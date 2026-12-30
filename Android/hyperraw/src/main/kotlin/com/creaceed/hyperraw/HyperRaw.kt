package com.creaceed.hyperraw

import com.creaceed.hyperraw.internal.NativeBindings

/** Public Kotlin entry point for HyperRAW. */
public object HyperRaw {
    /** Identifies the loaded native implementation. */
    @JvmStatic
    public fun nativeVersion(): String = NativeBindings.nativeVersion()
}
