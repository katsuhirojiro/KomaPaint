package org.qtproject.qt.android;

import android.os.SystemClock;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.View;

// Emulator-only fixture. This class is never packaged in production APKs.
// It creates genuine Android MotionEvents with a batched fast corner and sends
// them through the actual QtWindow.onTouchEvent entry point.
public final class KomaAndroidMotionTest {
    private static MotionEvent event(long down, long at, int action, float x, float y, float pressure) {
        return event(down, at, action, x, y, pressure, MotionEvent.TOOL_TYPE_FINGER);
    }

    private static MotionEvent event(long down, long at, int action, float x, float y, float pressure, int tool) {
        MotionEvent.PointerProperties p = new MotionEvent.PointerProperties();
        p.id = 0;
        p.toolType = tool;
        MotionEvent.PointerCoords c = coords(x, y, pressure);
        if (tool == MotionEvent.TOOL_TYPE_STYLUS) setPenTilt(c);
        return MotionEvent.obtain(down, at, action, 1, new MotionEvent.PointerProperties[]{p},
                new MotionEvent.PointerCoords[]{c}, 0, 0, 1, 1, 1, 0,
                tool == MotionEvent.TOOL_TYPE_STYLUS ? InputDevice.SOURCE_STYLUS : InputDevice.SOURCE_TOUCHSCREEN, 0);
    }

    private static MotionEvent.PointerCoords coords(float x, float y, float pressure) {
        MotionEvent.PointerCoords c = new MotionEvent.PointerCoords();
        c.x = x; c.y = y; c.pressure = pressure; c.size = 0.5f;
        c.touchMajor = 4.0f; c.touchMinor = 3.0f;
        return c;
    }

    private static void setPenTilt(MotionEvent.PointerCoords c) {
        c.setAxisValue(MotionEvent.AXIS_TILT, 0.5f);
        c.orientation = 0.7f;
    }
    private static MotionEvent.PointerCoords penCoords(float x, float y, float pressure) {
        MotionEvent.PointerCoords c = coords(x, y, pressure);
        setPenTilt(c);
        return c;
    }

    public static boolean send(View window, float x, float y, float scale) {
        if (window == null || scale <= 0) return false;
        int id = window.getId();
        long t = SystemClock.uptimeMillis() - 200;
        MotionEvent down = event(t, t, MotionEvent.ACTION_DOWN, x, y, 0.3f);
        MotionEvent move = event(t, t + 8, MotionEvent.ACTION_MOVE, x + 10.25f * scale, y, 0.4f);
        move.addBatch(t + 16, new MotionEvent.PointerCoords[]{coords(x + 10.25f * scale, y + 18.75f * scale, 0.6f)}, 0);
        move.addBatch(t + 24, new MotionEvent.PointerCoords[]{coords(x + 25.5f * scale, y + 18.75f * scale, 0.8f)}, 0);
        MotionEvent up = event(t, t + 32, MotionEvent.ACTION_UP, x + 30.5f * scale, y + 18.75f * scale, 0.0f);
        try {
            if (move.getHistorySize() != 2) return false;
            window.onTouchEvent(down);
            window.onTouchEvent(move);
            window.onTouchEvent(up);
            long second = t + 48;
            MotionEvent down2 = event(second, second, MotionEvent.ACTION_DOWN, x + 45 * scale, y, 0.5f);
            MotionEvent cancel = event(second, second + 8, MotionEvent.ACTION_CANCEL, x + 45 * scale, y, 0.5f);
            try {
                window.onTouchEvent(down2);
                window.onTouchEvent(cancel);
            } finally { down2.recycle(); cancel.recycle(); }
            long penTime = t + 72;
            float penY = y + 35 * scale;
            MotionEvent penDown = event(penTime, penTime, MotionEvent.ACTION_DOWN, x, penY, 0.3f, MotionEvent.TOOL_TYPE_STYLUS);
            MotionEvent penMove = event(penTime, penTime + 8, MotionEvent.ACTION_MOVE, x + 10.25f * scale, penY, 0.4f, MotionEvent.TOOL_TYPE_STYLUS);
            penMove.addBatch(penTime + 16, new MotionEvent.PointerCoords[]{penCoords(x + 10.25f * scale, penY + 18.75f * scale, 0.6f)}, 0);
            penMove.addBatch(penTime + 24, new MotionEvent.PointerCoords[]{penCoords(x + 25.5f * scale, penY + 18.75f * scale, 0.8f)}, 0);
            MotionEvent penUp = event(penTime, penTime + 32, MotionEvent.ACTION_UP, x + 30.5f * scale, penY + 18.75f * scale, 0.0f, MotionEvent.TOOL_TYPE_STYLUS);
            try {
                if (penMove.getHistorySize() != 2) return false;
                window.onTouchEvent(penDown);
                window.onTouchEvent(penMove);
                window.onTouchEvent(penUp);
            } finally { penDown.recycle(); penMove.recycle(); penUp.recycle(); }
            return true;
        } finally { down.recycle(); move.recycle(); up.recycle(); }
    }
    // Separate calls let C++ inspect the document and undo stack between gestures.
    public static boolean gesture(View window, float x, float y, float scale, int tool, boolean cancel) {
        if (window == null || scale <= 0) return false;
        long t = SystemClock.uptimeMillis() - 100;
        MotionEvent down = event(t, t, MotionEvent.ACTION_DOWN, x, y, 0.5f, tool);
        MotionEvent move = event(t, t + 8, MotionEvent.ACTION_MOVE, x + 10 * scale, y, 0.6f, tool);
        move.addBatch(t + 16, new MotionEvent.PointerCoords[]{coords(x + 10 * scale, y + 12 * scale, 0.7f)}, 0);
        move.addBatch(t + 24, new MotionEvent.PointerCoords[]{coords(x + 20 * scale, y + 12 * scale, 0.8f)}, 0);
        MotionEvent end = event(t, t + 32, cancel ? MotionEvent.ACTION_CANCEL : MotionEvent.ACTION_UP,
                                x + 25 * scale, y + 12 * scale, 0.5f, tool);
        try {
            if (move.getHistorySize() != 2) return false;
            window.onTouchEvent(down);
            window.onTouchEvent(move);
            window.onTouchEvent(end);
            return true;
        } finally { down.recycle(); move.recycle(); end.recycle(); }
    }

    // API 33's FLAG_CANCELED on a non-final stylus pointer-up must cancel
    // the pen, not turn it into a normal release. The finger remains down.
    public static boolean canceledPenWithFinger(View window, float x, float y, float scale) {
        long t = SystemClock.uptimeMillis() - 100;
        MotionEvent.PointerProperties pen = new MotionEvent.PointerProperties();
        pen.id=0; pen.toolType=MotionEvent.TOOL_TYPE_STYLUS;
        MotionEvent.PointerProperties finger = new MotionEvent.PointerProperties();
        finger.id=1; finger.toolType=MotionEvent.TOOL_TYPE_FINGER;
        MotionEvent.PointerProperties[] both={pen,finger};
        MotionEvent.PointerCoords a=penCoords(x,y,.7f), b=coords(x+50*scale,y,.5f);
        MotionEvent down=event(t,t,MotionEvent.ACTION_DOWN,x,y,.7f,MotionEvent.TOOL_TYPE_STYLUS);
        MotionEvent fingerDown=MotionEvent.obtain(t,t+4,MotionEvent.ACTION_POINTER_DOWN | (1 << MotionEvent.ACTION_POINTER_INDEX_SHIFT),
                2,both,new MotionEvent.PointerCoords[]{a,b},0,0,1,1,1,0,InputDevice.SOURCE_TOUCHSCREEN,0);
        MotionEvent move=MotionEvent.obtain(t,t+8,MotionEvent.ACTION_MOVE,2,both,
                new MotionEvent.PointerCoords[]{penCoords(x+15*scale,y+5*scale,.8f),b},0,0,1,1,1,0,InputDevice.SOURCE_TOUCHSCREEN,0);
        // FLAG_CANCELED is 32; use its numeric value so the fixture still
        // compiles against Android SDKs predating API 33.
        MotionEvent cancel=MotionEvent.obtain(t,t+16,MotionEvent.ACTION_POINTER_UP,2,both,
                new MotionEvent.PointerCoords[]{penCoords(x+15*scale,y+5*scale,.8f),b},0,0,1,1,1,0,InputDevice.SOURCE_TOUCHSCREEN,32);
        MotionEvent fingerUp=MotionEvent.obtain(t,t+20,MotionEvent.ACTION_UP,1,new MotionEvent.PointerProperties[]{finger},
                new MotionEvent.PointerCoords[]{b},0,0,1,1,1,0,InputDevice.SOURCE_TOUCHSCREEN,0);
        try { for(MotionEvent e:new MotionEvent[]{down,fingerDown,move,cancel,fingerUp}) window.onTouchEvent(e); return true; }
        finally { down.recycle();fingerDown.recycle();move.recycle();cancel.recycle();fingerUp.recycle(); }
    }

    public static boolean mixed(View window, float x, float y, float scale) {
        long t = SystemClock.uptimeMillis() - 100;
        int id = window.getId();
        MotionEvent.PointerProperties pen = new MotionEvent.PointerProperties();
        pen.id = 0; pen.toolType = MotionEvent.TOOL_TYPE_STYLUS;
        MotionEvent.PointerProperties finger = new MotionEvent.PointerProperties();
        finger.id = 1; finger.toolType = MotionEvent.TOOL_TYPE_FINGER;
        MotionEvent.PointerProperties[] both = {pen, finger};
        MotionEvent.PointerCoords a = coords(x, y, 0.5f);
        MotionEvent.PointerCoords b = coords(x + 55 * scale, y, 0.5f);
        MotionEvent down = event(t, t, MotionEvent.ACTION_DOWN, x, y, 0.5f, MotionEvent.TOOL_TYPE_STYLUS);
        MotionEvent second = MotionEvent.obtain(t, t+4, MotionEvent.ACTION_POINTER_DOWN | (1 << MotionEvent.ACTION_POINTER_INDEX_SHIFT),
                2, both, new MotionEvent.PointerCoords[]{a,b}, 0, 0, 1, 1, 1, 0, InputDevice.SOURCE_TOUCHSCREEN, 0);
        MotionEvent move = MotionEvent.obtain(t, t+8, MotionEvent.ACTION_MOVE, 2, both,
                new MotionEvent.PointerCoords[]{coords(x+10*scale,y,0.6f),b}, 0, 0, 1, 1, 1, 0, InputDevice.SOURCE_TOUCHSCREEN, 0);
        move.addBatch(t+16, new MotionEvent.PointerCoords[]{coords(x+10*scale,y+12*scale,0.7f),b}, 0);
        move.addBatch(t+24, new MotionEvent.PointerCoords[]{coords(x+20*scale,y+12*scale,0.8f),b}, 0);
        MotionEvent fingerUp = MotionEvent.obtain(t, t+28, MotionEvent.ACTION_POINTER_UP | (1 << MotionEvent.ACTION_POINTER_INDEX_SHIFT),
                2, both, new MotionEvent.PointerCoords[]{coords(x+20*scale,y+12*scale,0.8f),b}, 0, 0, 1, 1, 1, 0, InputDevice.SOURCE_TOUCHSCREEN, 0);
        MotionEvent up = event(t,t+32,MotionEvent.ACTION_UP,x+25*scale,y+12*scale,0f,MotionEvent.TOOL_TYPE_STYLUS);
        try {
            if (move.getHistorySize() != 2) return false;
            for (MotionEvent e : new MotionEvent[]{down, second, move, fingerUp, up})
                window.onTouchEvent(e);
            return true;
        } finally { down.recycle(); second.recycle(); move.recycle(); fingerUp.recycle(); up.recycle(); }
    }

    public static boolean interrupted(View window, float x, float y, float scale, boolean start) {
        long t = SystemClock.uptimeMillis() - 20;
        MotionEvent event = event(t, t, start ? MotionEvent.ACTION_DOWN : MotionEvent.ACTION_CANCEL,
                                  x, y, 0.7f, MotionEvent.TOOL_TYPE_STYLUS);
        try { window.onTouchEvent(event); return true; } finally { event.recycle(); }
    }

}
