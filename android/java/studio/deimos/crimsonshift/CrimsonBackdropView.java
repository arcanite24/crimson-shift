package studio.deimos.crimsonshift;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RadialGradient;
import android.graphics.Shader;
import android.view.View;

/**
 * Renders Crimson Shift's racing-carbon & crimson atmospheric backdrop:
 * diagonal crimson-to-obsidian gradient, apex radial glow, telemetry stripe accents,
 * and layered circuit elevation curves matching the desktop Avalonia launcher.
 */
final class CrimsonBackdropView extends View {
    private final Paint bgPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint glowPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint stripePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint backCurvePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint frontCurvePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path backPath = new Path();
    private final Path frontPath = new Path();
    private final Path stripePath = new Path();

    CrimsonBackdropView(Context context) {
        super(context);
        backCurvePaint.setStyle(Paint.Style.FILL);
        frontCurvePaint.setStyle(Paint.Style.FILL);
        stripePaint.setStyle(Paint.Style.STROKE);
        stripePaint.setColor(0x18E4425C);
    }

    @Override
    protected void onSizeChanged(int w, int h, int oldw, int oldh) {
        super.onSizeChanged(w, h, oldw, oldh);
        if (w <= 0 || h <= 0) return;

        bgPaint.setShader(new LinearGradient(
                0f, 0f, w, h,
                new int[] {0xFF4A1120, 0xFF210C13, 0xFF0D090B},
                new float[] {0f, 0.48f, 1f},
                Shader.TileMode.CLAMP));

        glowPaint.setShader(new RadialGradient(
                w * 0.16f, h * 0.24f, Math.max(w, h) * 0.65f,
                new int[] {0x24E4425C, 0x000D090B},
                new float[] {0f, 1f},
                Shader.TileMode.CLAMP));

        stripePaint.setStrokeWidth(Math.max(2f, h * 0.004f));
        stripePath.reset();
        stripePath.moveTo(w * 0.68f, 0f);
        stripePath.lineTo(w * 0.56f, h);
        stripePath.moveTo(w * 0.72f, 0f);
        stripePath.lineTo(w * 0.60f, h);

        float backH = Math.max(h * 0.34f, 120f);
        float backTop = h - backH;
        backPath.reset();
        backPath.moveTo(0f, h);
        backPath.lineTo(0f, backTop + backH * 0.72f);
        backPath.cubicTo(
                w * 0.16f, backTop + backH * 0.48f,
                w * 0.32f, backTop + backH * 0.80f,
                w * 0.48f, backTop + backH * 0.46f);
        backPath.cubicTo(
                w * 0.66f, backTop + backH * 0.12f,
                w * 0.82f, backTop + backH * 0.52f,
                w, backTop + backH * 0.26f);
        backPath.lineTo(w, h);
        backPath.close();
        backCurvePaint.setShader(new LinearGradient(
                0f, backTop, 0f, h,
                0x8C5E1629, 0x8C0D090B,
                Shader.TileMode.CLAMP));

        float frontH = Math.max(h * 0.20f, 72f);
        float frontTop = h - frontH;
        frontPath.reset();
        frontPath.moveTo(0f, h);
        frontPath.lineTo(0f, frontTop + frontH * 0.70f);
        frontPath.cubicTo(
                w * 0.20f, frontTop + frontH * 0.42f,
                w * 0.38f, frontTop + frontH * 0.78f,
                w * 0.56f, frontTop + frontH * 0.40f);
        frontPath.cubicTo(
                w * 0.74f, frontTop + frontH * 0.08f,
                w * 0.88f, frontTop + frontH * 0.52f,
                w, frontTop + frontH * 0.28f);
        frontPath.lineTo(w, h);
        frontPath.close();
        frontCurvePaint.setShader(new LinearGradient(
                0f, frontTop, 0f, h,
                0xE63A0E1A, 0xE60D090B,
                Shader.TileMode.CLAMP));
    }

    @Override
    protected void onDraw(Canvas canvas) {
        canvas.drawRect(0f, 0f, getWidth(), getHeight(), bgPaint);
        canvas.drawRect(0f, 0f, getWidth(), getHeight(), glowPaint);
        canvas.drawPath(stripePath, stripePaint);
        canvas.drawPath(backPath, backCurvePaint);
        canvas.drawPath(frontPath, frontCurvePaint);
    }
}
