package org.cirnobox.riox;
import android.view.Surface;
import android.view.InputEvent;
interface IDisplay {
    int create(in Surface surface, int w, int h, int dpi, boolean desktop) = 0;
    boolean resize(int id, in Surface surface, int w, int h, int dpi) = 1;
    void launch(int id, String component) = 2;
    String top(int id) = 3;
    boolean input(int id, in InputEvent event) = 4;
    void release(int id) = 5;
    boolean panel(boolean on) = 6;
    void watch(IBinder client) = 7;
    void destroy() = 16777114;
}
