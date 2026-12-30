# Native methods are registered by name from JNI_OnLoad. Preserve the binding
# class and method names when a consuming application enables R8.
-keep class com.creaceed.hyperraw.internal.NativeBindings {
    native <methods>;
}

-keep interface com.creaceed.hyperraw.internal.NativeCallback {
    void onEvent(int, long, java.lang.Object[]);
}
-keepclassmembers class * implements com.creaceed.hyperraw.internal.NativeCallback {
    public void onEvent(int, long, java.lang.Object[]);
}
-keep class com.creaceed.hyperraw.HyperRawException {
    public <init>(java.lang.String);
}
