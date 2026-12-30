package io.github.darrenhd23.amiwave;

import android.os.Bundle;
import android.view.WindowManager;
import org.libsdl.app.SDLActivity;

/* AmiWave on Android: SDL runs the C program (desktop/dmain.c). */
public class AmiWaveActivity extends SDLActivity {
    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
    }
}
