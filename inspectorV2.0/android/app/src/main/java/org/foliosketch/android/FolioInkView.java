package org.foliosketch.android;

import android.content.Context;
import android.graphics.PixelFormat;
import android.os.Build;
import android.util.AttributeSet;
import android.view.MotionEvent;
import android.view.SurfaceView;
import androidx.annotation.NonNull;
import androidx.annotation.Nullable;
import androidx.annotation.RequiresApi;
import androidx.graphics.lowlatency.BufferInfo;
import androidx.graphics.lowlatency.GLFrontBufferedRenderer;
import androidx.graphics.opengl.egl.EGLManager;
import java.util.Collection;

/**
 * Dumb hardware front-buffer scanout container.
 *
 * Pushes ALL rendering (ink + document + Dear ImGui) exclusively through
 * GLFrontBufferedRenderer's front-buffered layer without multi-buffer swap latency.
 */
@RequiresApi(Build.VERSION_CODES.Q)
public class FolioInkView extends SurfaceView {

    private static FolioInkView sInstance = null;
    private long mEngineHandle = 0;
    private GLFrontBufferedRenderer<Object> mFrontBufferedRenderer;

    private final GLFrontBufferedRenderer.Callback<Object> mRendererCallback =
        new GLFrontBufferedRenderer.Callback<Object>() {
            @Override
            public void onDrawFrontBufferedLayer(
                @NonNull EGLManager eglManager,
                int width,
                int height,
                @NonNull BufferInfo bufferInfo,
                @NonNull float[] transform,
                @NonNull Object param
            ) {
                if (mEngineHandle != 0) {
                    FolioNativeBridge.nativeUpdateSurfaceTransform(mEngineHandle, transform);
                    FolioNativeBridge.nativeRenderWet(mEngineHandle, width, height, transform);
                }
            }

            @Override
            public void onDrawMultiBufferedLayer(
                @NonNull EGLManager eglManager,
                int width,
                int height,
                @NonNull BufferInfo bufferInfo,
                @NonNull float[] transform,
                @NonNull Collection<? extends Object> params
            ) {
                // Intentionally unused: ALL rendering goes through the front buffer
            }
        };

    public static void requestFrontBufferRenderFromNative() {
        FolioInkView view = sInstance;
        if (view != null && view.mFrontBufferedRenderer != null) {
            view.mFrontBufferedRenderer.renderFrontBufferedLayer(view);
        }
    }

    public FolioInkView(@NonNull Context context) {
        super(context);
        init();
    }

    public FolioInkView(@NonNull Context context, @Nullable AttributeSet attrs) {
        super(context, attrs);
        init();
    }

    public FolioInkView(@NonNull Context context, @Nullable AttributeSet attrs, int defStyleAttr) {
        super(context, attrs, defStyleAttr);
        init();
    }

    private void init() {
        sInstance = this;
        setZOrderOnTop(true);
        getHolder().setFormat(PixelFormat.TRANSLUCENT);
        mEngineHandle = FolioNativeBridge.nativeCreateEngine();
        mFrontBufferedRenderer = new GLFrontBufferedRenderer<>(this, mRendererCallback);
        post(new Runnable() {
            @Override
            public void run() {
                if (mFrontBufferedRenderer != null) {
                    mFrontBufferedRenderer.renderFrontBufferedLayer(FolioInkView.this);
                }
            }
        });
    }

    public void clearCanvas() {
        if (mEngineHandle != 0) {
            FolioNativeBridge.nativeClearCanvas(mEngineHandle);
            if (mFrontBufferedRenderer != null) {
                mFrontBufferedRenderer.renderFrontBufferedLayer(this);
            }
        }
    }

    public void requestMultiBufferRender() {
        if (mFrontBufferedRenderer != null) {
            mFrontBufferedRenderer.renderFrontBufferedLayer(this);
        }
    }

    public void release() {
        if (sInstance == this) {
            sInstance = null;
        }
        if (mFrontBufferedRenderer != null) {
            mFrontBufferedRenderer.release(false);
            mFrontBufferedRenderer = null;
        }
        if (mEngineHandle != 0) {
            FolioNativeBridge.nativeDestroyEngine(mEngineHandle);
            mEngineHandle = 0;
        }
    }

    // Stylus lift bridging: a very light pen is reported as lifted and down again a moment later.
    // The lift is held back briefly; if the pen returns close by, the stroke simply continues.
    private static final long  LIFT_BRIDGE_MS       = 60;
    private static final float LIFT_BRIDGE_SLACK_MM = 2.0f;

    private Runnable mPendingLift;
    private float mLiftX, mLiftY;
    private long  mLiftTimeMs;
    private int   mLiftPointerId;
    private float mPenX, mPenY, mPenSpeedPxPerMs;
    private long  mPenTimeMs;

    private void trackPen(float x, float y, long timeMs) {
        final long dt = timeMs - mPenTimeMs;
        if (dt > 0) {
            mPenSpeedPxPerMs = (float) Math.hypot(x - mPenX, y - mPenY) / dt;
        }
        mPenX = x;
        mPenY = y;
        mPenTimeMs = timeMs;
    }

    private void flushPendingLift() {
        final Runnable lift = mPendingLift;
        if (lift != null) {
            removeCallbacks(lift);
            lift.run();
        }
    }

    /** True if this pen-down continues the stroke whose lift is still being held back. */
    private boolean resumesStroke(MotionEvent event, int index) {
        if (mPendingLift == null || event.getPointerId(index) != mLiftPointerId) {
            return false;
        }
        final long gapMs = event.getEventTime() - mLiftTimeMs;
        final float distancePx = (float) Math.hypot(event.getX(index) - mLiftX, event.getY(index) - mLiftY);
        final float pxPerMm = getResources().getDisplayMetrics().densityDpi / 25.4f;
        // A moving pen travels during the gap, so faster strokes are allowed to land further away
        final float allowedPx = LIFT_BRIDGE_SLACK_MM * pxPerMm + mPenSpeedPxPerMs * gapMs;
        final boolean resumes = gapMs <= LIFT_BRIDGE_MS && distancePx <= allowedPx;
        android.util.Log.i("FolioInkView", "lift gap=" + gapMs + "ms distance=" + (distancePx / pxPerMm)
                + "mm allowed=" + (allowedPx / pxPerMm) + "mm bridged=" + resumes);
        return resumes;
    }

    // AXIS_TILT is the angle from upright; AXIS_ORIENTATION is its direction, 0 = screen up, clockwise
    private static float tiltX(float tilt, float orientation) {
        return tilt * (float) Math.sin(orientation);
    }

    private static float tiltY(float tilt, float orientation) {
        return -tilt * (float) Math.cos(orientation);
    }

    @Override
    public boolean onTouchEvent(MotionEvent event) {
        final int actionIndex = event.getActionIndex();
        final int toolType = (actionIndex >= 0 && actionIndex < event.getPointerCount())
            ? event.getToolType(actionIndex)
            : event.getToolType(0);

        final boolean isStylus = (toolType == MotionEvent.TOOL_TYPE_STYLUS ||
                                  toolType == MotionEvent.TOOL_TYPE_ERASER);

        if (mEngineHandle == 0 || mFrontBufferedRenderer == null) {
            return super.onTouchEvent(event);
        }

        // Request unbuffered dispatch for all input so everything bypasses OS VSYNC batching
        requestUnbufferedDispatch(event);

        final int action = event.getActionMasked();
        final int pointerId = event.getPointerId(actionIndex);
        final float tilt = event.getAxisValue(MotionEvent.AXIS_TILT, actionIndex);
        final float orientation = event.getAxisValue(MotionEvent.AXIS_ORIENTATION, actionIndex);
        final float tiltX = tiltX(tilt, orientation);
        final float tiltY = tiltY(tilt, orientation);

        switch (action) {
            case MotionEvent.ACTION_DOWN:
            case MotionEvent.ACTION_POINTER_DOWN: {
                if (isStylus) {
                    final boolean resumes = resumesStroke(event, actionIndex);
                    trackPen(event.getX(actionIndex), event.getY(actionIndex), event.getEventTime());
                    if (resumes) {
                        removeCallbacks(mPendingLift);
                        mPendingLift = null;
                        FolioNativeBridge.nativeIngestPacket(
                            mEngineHandle,
                            event.getX(actionIndex), event.getY(actionIndex), event.getPressure(actionIndex),
                            tiltX, tiltY,
                            event.getEventTime() * 1_000_000L,
                            false, false, true, pointerId
                        );
                        mFrontBufferedRenderer.renderFrontBufferedLayer(this);
                        return true;
                    }
                    flushPendingLift();
                }
                FolioNativeBridge.nativeIngestPacket(
                    mEngineHandle,
                    event.getX(actionIndex), event.getY(actionIndex), event.getPressure(actionIndex),
                    tiltX, tiltY,
                    event.getEventTime() * 1_000_000L,
                    true, false, isStylus, pointerId
                );
                mFrontBufferedRenderer.renderFrontBufferedLayer(this);
                return true;
            }

            case MotionEvent.ACTION_MOVE: {
                // A move carries every pointer, so each needs its own tool type (a palm may be pointer 0)
                for (int p = 0; p < event.getPointerCount(); ++p) {
                    final int type = event.getToolType(p);
                    final boolean stylus = (type == MotionEvent.TOOL_TYPE_STYLUS ||
                                            type == MotionEvent.TOOL_TYPE_ERASER);
                    final int id = event.getPointerId(p);
                    if (stylus) {
                        trackPen(event.getX(p), event.getY(p), event.getEventTime());
                        // Drain historical high-frequency samples from digitizer batch (240Hz / 480Hz report rate)
                        for (int h = 0; h < event.getHistorySize(); ++h) {
                            FolioNativeBridge.nativeIngestPacket(
                                mEngineHandle,
                                event.getHistoricalX(p, h), event.getHistoricalY(p, h),
                                Math.min(event.getHistoricalPressure(p, h), 1.0f),
                                tiltX(event.getHistoricalAxisValue(MotionEvent.AXIS_TILT, p, h),
                                      event.getHistoricalAxisValue(MotionEvent.AXIS_ORIENTATION, p, h)),
                                tiltY(event.getHistoricalAxisValue(MotionEvent.AXIS_TILT, p, h),
                                      event.getHistoricalAxisValue(MotionEvent.AXIS_ORIENTATION, p, h)),
                                event.getHistoricalEventTime(h) * 1_000_000L,
                                false, false, true, id
                            );
                        }
                    }
                    FolioNativeBridge.nativeIngestPacket(
                        mEngineHandle,
                        event.getX(p), event.getY(p), Math.min(event.getPressure(p), 1.0f),
                        tiltX(event.getAxisValue(MotionEvent.AXIS_TILT, p),
                              event.getAxisValue(MotionEvent.AXIS_ORIENTATION, p)),
                        tiltY(event.getAxisValue(MotionEvent.AXIS_TILT, p),
                              event.getAxisValue(MotionEvent.AXIS_ORIENTATION, p)),
                        event.getEventTime() * 1_000_000L,
                        false, false, stylus, id
                    );
                }

                mFrontBufferedRenderer.renderFrontBufferedLayer(this);
                return true;
            }

            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_POINTER_UP:
            case MotionEvent.ACTION_CANCEL: {
                final float x = event.getX(actionIndex);
                final float y = event.getY(actionIndex);
                final float p = Math.min(event.getPressure(actionIndex), 1.0f);
                final long timeMs = event.getEventTime();
                final long handle = mEngineHandle;
                final Runnable lift = () -> {
                    mPendingLift = null;
                    if (mFrontBufferedRenderer == null || mEngineHandle != handle) {
                        return;
                    }
                    FolioNativeBridge.nativeIngestPacket(
                        handle, x, y, p, tiltX, tiltY, timeMs * 1_000_000L,
                        false, true, isStylus, pointerId
                    );
                    mFrontBufferedRenderer.renderFrontBufferedLayer(this);
                };
                if (isStylus && action != MotionEvent.ACTION_CANCEL) {
                    flushPendingLift();
                    mLiftX = x;
                    mLiftY = y;
                    mLiftTimeMs = timeMs;
                    mLiftPointerId = pointerId;
                    mPendingLift = lift;
                    postDelayed(lift, LIFT_BRIDGE_MS);
                    // The stroke is held open, but the predicted tip must not sit there meanwhile
                    FolioNativeBridge.nativePenLifting(mEngineHandle);
                    mFrontBufferedRenderer.renderFrontBufferedLayer(this);
                } else {
                    lift.run();
                }
                return true;
            }

            default:
                break;
        }

        return super.onTouchEvent(event);
    }
}
