package org.foliosketch.inspector;

import android.content.Context;
import android.os.Build;
import android.view.MotionEvent;
import android.view.View;
import org.libsdl.app.SDL;
import org.libsdl.app.SDLActivity;
import org.libsdl.app.SDLSurface;

/**
 * Starts the inspector. SDL does everything except the pen, which is read here to keep the time of
 * every sample. See pen_input.hpp.
 */
public class InspectorActivity extends SDLActivity {
    // The same numbers as in pen_input.cpp
    private static final int DOWN = 0;
    private static final int MOVE = 1;
    private static final int UP = 2;

    private static native void onPenSample(
            int action, float x, float y, float pressure, float tiltX, float tiltY, long timeNs);

    @Override
    protected String[] getLibraries() {
        return new String[] {"main"};
    }

    @Override
    protected int getInitSubsystems() {
        return SDL.SDL_INIT_VIDEO;
    }

    @Override
    protected SDLSurface createSDLSurface(Context context) {
        return new PenSurface(context);
    }

    private static class PenSurface extends SDLSurface {
        PenSurface(Context context) {
            super(context);
        }

        @Override
        public boolean onTouch(View view, MotionEvent event) {
            final int pen = findPen(event);
            if (pen < 0) return super.onTouch(view, event); // Fingers and the mouse

            requestUnbufferedDispatch(event); // Samples come at once, not once per frame
            switch (event.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    send(DOWN, event, pen);
                    break;
                case MotionEvent.ACTION_MOVE:
                    // Those that came since the last event, then the newest
                    for (int i = 0; i < event.getHistorySize(); ++i) sendEarlier(event, pen, i);
                    send(MOVE, event, pen);
                    break;
                case MotionEvent.ACTION_UP:
                case MotionEvent.ACTION_CANCEL:
                    send(UP, event, pen);
                    break;
                default:
                    break;
            }
            return true;
        }

        /** The pen above the glass. Tells where it went if it only lost contact for a moment. */
        @Override
        public boolean onHoverEvent(MotionEvent event) {
            final int pen = findPen(event);
            if (pen < 0) return super.onHoverEvent(event); // The mouse
            for (int i = 0; i < event.getHistorySize(); ++i) sendEarlier(event, pen, i);
            send(MOVE, event, pen);
            return true;
        }

        private static int findPen(MotionEvent event) {
            for (int i = 0; i < event.getPointerCount(); ++i) {
                if (event.getToolType(i) == MotionEvent.TOOL_TYPE_STYLUS) return i;
            }
            return -1;
        }

        private static void send(int action, MotionEvent event, int pen) {
            // Older Android versions only have milliseconds
            final long timeNs = Build.VERSION.SDK_INT >= 34
                    ? event.getEventTimeNanos() : event.getEventTime() * 1_000_000L;
            send(action, event.getX(pen), event.getY(pen), event.getPressure(pen),
                    event.getAxisValue(MotionEvent.AXIS_TILT, pen),
                    event.getAxisValue(MotionEvent.AXIS_ORIENTATION, pen), timeNs);
        }

        private static void sendEarlier(MotionEvent event, int pen, int i) {
            final long timeNs = Build.VERSION.SDK_INT >= 34
                    ? event.getHistoricalEventTimeNanos(i)
                    : event.getHistoricalEventTime(i) * 1_000_000L;
            send(MOVE, event.getHistoricalX(pen, i), event.getHistoricalY(pen, i),
                    event.getHistoricalPressure(pen, i),
                    event.getHistoricalAxisValue(MotionEvent.AXIS_TILT, pen, i),
                    event.getHistoricalAxisValue(MotionEvent.AXIS_ORIENTATION, pen, i), timeNs);
        }

        /**
         * Tilt is from upright. Orientation is where the tip points: 0 is up, and it turns
         * clockwise. The pen itself leans the other way, and that is what we pass on.
         */
        private static void send(int action, float x, float y, float pressure, float tilt,
                float orientation, long timeNs) {
            final float degrees = (float) Math.toDegrees(tilt);
            onPenSample(action, x, y, Math.min(pressure, 1.0f),
                    -degrees * (float) Math.sin(orientation),
                    degrees * (float) Math.cos(orientation), timeNs);
        }
    }
}
