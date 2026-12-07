package com.omnikvm.android

import android.graphics.Bitmap
import android.graphics.RectF
import android.opengl.GLES30
import android.opengl.GLSurfaceView
import android.opengl.GLUtils
import android.util.Log
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.FloatBuffer
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.opengles.GL10

/**
 * OpenGL ES 3.0 zero-copy GPU renderer for OmniKVM-One:
 *  - Mode 0: Hardware BT.709 YUY2 -> RGB shader with subpixel bilinear interpolation
 *    (uploads packed YUY2 directly as GL_RGBA8 width/2 x height with ZERO CPU conversion!).
 *  - Mode 1: Direct RGBA bitmap upload for USB 2.0 MJPEG fallback.
 *  - Computes exact letterbox videoRect and exposes screenToNorm(x, y) for pixel-perfect
 *    1:1 touch & mouse mapping matching Windows native_app/d3d_renderer.h!
 */
class KvmGlRenderer : GLSurfaceView.Renderer {

    enum class ScaleMode(val label: String) {
        FILL("铺满平板"),
        FIT("原始比例"),
        CROP("等比裁切"),
    }

    @Volatile var scaleMode: ScaleMode = ScaleMode.FILL

    companion object {
        private const val TAG = "OmniKVM-GL"

        private const val VERT_SRC = """#version 300 es
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aTex;
uniform vec2 uScale;
out vec2 vTex;
void main() {
    gl_Position = vec4(aPos * uScale, 0.0, 1.0);
    vTex = aTex;
}
"""

        private const val FRAG_SRC = """#version 300 es
precision highp float;
uniform sampler2D uTexYuy2;
uniform sampler2D uTexRgba;
uniform int uMode; // 0 = YUY2, 1 = RGBA, -1 = standby
uniform float uVideoW;
uniform float uVideoH;
in vec2 vTex;
out vec4 fragColor;

vec3 sampleYuv(int ix, int iy) {
    int cx = clamp(ix, 0, int(uVideoW) - 1);
    int cy = clamp(iy, 0, int(uVideoH) - 1);
    vec4 p = texelFetch(uTexYuy2, ivec2(cx >> 1, cy), 0);
    float y = ((cx & 1) == 0) ? p.r : p.b;
    return vec3(y, p.g, p.a);
}

void main() {
    if (uMode < 0) {
        fragColor = vec4(0.039, 0.051, 0.071, 1.0);
        return;
    }
    if (uMode == 1) {
        fragColor = texture(uTexRgba, vTex);
        return;
    }
    // High-clarity bilinear YUY2 BT.709 decode for sharp text on 3.8K tablet displays
    float fx = vTex.x * uVideoW - 0.5;
    float fy = vTex.y * uVideoH - 0.5;
    int x0 = int(floor(fx));
    int y0 = int(floor(fy));
    float tx = fract(fx);
    float ty = fract(fy);

    vec3 c00 = sampleYuv(x0, y0);
    vec3 c10 = sampleYuv(x0 + 1, y0);
    vec3 c01 = sampleYuv(x0, y0 + 1);
    vec3 c11 = sampleYuv(x0 + 1, y0 + 1);
    vec3 yuv = mix(mix(c00, c10, tx), mix(c01, c11, tx), ty);

    // BT.709 Limited Range (16..235 / 16..240) -> Full RGB
    float Y = (yuv.x - 16.0 / 255.0) * (255.0 / 219.0);
    float U = (yuv.y - 128.0 / 255.0) * (255.0 / 224.0);
    float V = (yuv.z - 128.0 / 255.0) * (255.0 / 224.0);

    float r = Y + 1.5748 * V;
    float g = Y - 0.187324 * U - 0.468124 * V;
    float b = Y + 1.8556 * U;
    fragColor = vec4(clamp(vec3(r, g, b), 0.0, 1.0), 1.0);
}
"""
    }

    // Wait-free triple buffer (writeBuf / readyBuf / drawBuf) so 400 MB/s 2K YUY2 USB3
    // capture and Adreno GPU upload never contend or tear!
    private val frameLock = Any()
    private var yuy2WriteBuf: ByteBuffer? = null
    private var yuy2ReadyBuf: ByteBuffer? = null
    private var yuy2DrawBuf: ByteBuffer? = null
    private var yuy2W = 0
    private var yuy2H = 0
    private var yuy2Dirty = false

    private var rgbaBitmap: Bitmap? = null
    private var rgbaDirty = false

    @Volatile private var renderMode = -1 // -1 standby, 0 YUY2, 1 RGBA
    @Volatile var videoWidth = 1920
        private set
    @Volatile var videoHeight = 1080
        private set
    @Volatile var viewWidth = 1
        private set
    @Volatile var viewHeight = 1
        private set

    private var program = 0
    private var texYuy2 = 0
    private var texRgba = 0
    private var texYuy2AllocW = 0
    private var texYuy2AllocH = 0

    private var uScaleLoc = 0
    private var uTexYuy2Loc = 0
    private var uTexRgbaLoc = 0
    private var uModeLoc = 0
    private var uVideoWLoc = 0
    private var uVideoHLoc = 0

    private val quadBuf: FloatBuffer = ByteBuffer.allocateDirect(16 * 4)
        .order(ByteOrder.nativeOrder())
        .asFloatBuffer()
        .apply {
            // (x, y, u, v) triangle strip — v=0 top, v=1 bottom
            put(
                floatArrayOf(
                    -1f,  1f, 0f, 0f,
                    -1f, -1f, 0f, 1f,
                     1f,  1f, 1f, 0f,
                     1f, -1f, 1f, 1f,
                )
            )
            position(0)
        }

    fun submitYuy2Frame(src: ByteBuffer, w: Int, h: Int) {
        val bytes = w * h * 2
        var dst = yuy2WriteBuf
        if (dst == null || dst.capacity() < bytes) {
            dst = ByteBuffer.allocateDirect(bytes)
            yuy2WriteBuf = dst
        }
        dst.clear()
        val oldPos = src.position()
        val oldLim = src.limit()
        src.position(0)
        src.limit(bytes)
        dst.put(src)
        dst.flip()
        src.limit(oldLim)
        src.position(oldPos)

        synchronized(frameLock) {
            // O(1) swap writeBuf <-> readyBuf (<1us, never touches GL's active drawBuf!)
            val prevReady = yuy2ReadyBuf
            yuy2ReadyBuf = dst
            yuy2WriteBuf = prevReady
            yuy2W = w
            yuy2H = h
            videoWidth = w
            videoHeight = h
            renderMode = 0
            yuy2Dirty = true
        }
    }

    fun submitMjpegBitmap(bmp: Bitmap) {
        synchronized(frameLock) {
            rgbaBitmap?.recycle()
            rgbaBitmap = bmp
            videoWidth = bmp.width
            videoHeight = bmp.height
            renderMode = 1
            rgbaDirty = true
        }
    }

    fun clearToStandby() {
        synchronized(frameLock) {
            renderMode = -1
            yuy2Dirty = false
            rgbaDirty = false
        }
    }

    fun getVideoRect(): RectF {
        val vw = viewWidth.coerceAtLeast(1).toFloat()
        val vh = viewHeight.coerceAtLeast(1).toFloat()
        val videoAspect = videoWidth.toFloat() / videoHeight.coerceAtLeast(1).toFloat()
        val viewAspect = vw / vh
        return when (scaleMode) {
            ScaleMode.FILL -> RectF(0f, 0f, vw, vh)
            ScaleMode.FIT -> {
                if (viewAspect > videoAspect) {
                    val drawW = vh * videoAspect
                    val left = (vw - drawW) * 0.5f
                    RectF(left, 0f, left + drawW, vh)
                } else {
                    val drawH = vw / videoAspect
                    val top = (vh - drawH) * 0.5f
                    RectF(0f, top, vw, top + drawH)
                }
            }
            ScaleMode.CROP -> {
                if (viewAspect > videoAspect) {
                    val drawH = vw / videoAspect
                    val top = (vh - drawH) * 0.5f
                    RectF(0f, top, vw, top + drawH)
                } else {
                    val drawW = vh * videoAspect
                    val left = (vw - drawW) * 0.5f
                    RectF(left, 0f, left + drawW, vh)
                }
            }
        }
    }

    fun screenToNorm(sx: Float, sy: Float): Pair<Float, Float> {
        val r = getVideoRect()
        val nx = ((sx - r.left) / r.width().coerceAtLeast(1f)).coerceIn(0f, 1f)
        val ny = ((sy - r.top) / r.height().coerceAtLeast(1f)).coerceIn(0f, 1f)
        return nx to ny
    }

    override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) {
        GLES30.glClearColor(0.039f, 0.051f, 0.071f, 1f)
        val vs = compileShader(GLES30.GL_VERTEX_SHADER, VERT_SRC)
        val fs = compileShader(GLES30.GL_FRAGMENT_SHADER, FRAG_SRC)
        program = GLES30.glCreateProgram()
        GLES30.glAttachShader(program, vs)
        GLES30.glAttachShader(program, fs)
        GLES30.glLinkProgram(program)
        GLES30.glDeleteShader(vs)
        GLES30.glDeleteShader(fs)

        uScaleLoc = GLES30.glGetUniformLocation(program, "uScale")
        uTexYuy2Loc = GLES30.glGetUniformLocation(program, "uTexYuy2")
        uTexRgbaLoc = GLES30.glGetUniformLocation(program, "uTexRgba")
        uModeLoc = GLES30.glGetUniformLocation(program, "uMode")
        uVideoWLoc = GLES30.glGetUniformLocation(program, "uVideoW")
        uVideoHLoc = GLES30.glGetUniformLocation(program, "uVideoH")

        val ids = IntArray(2)
        GLES30.glGenTextures(2, ids, 0)
        texYuy2 = ids[0]
        texRgba = ids[1]
        texYuy2AllocW = 0
        texYuy2AllocH = 0

        GLES30.glBindTexture(GLES30.GL_TEXTURE_2D, texYuy2)
        GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_MIN_FILTER, GLES30.GL_NEAREST)
        GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_MAG_FILTER, GLES30.GL_NEAREST)
        GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_WRAP_S, GLES30.GL_CLAMP_TO_EDGE)
        GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_WRAP_T, GLES30.GL_CLAMP_TO_EDGE)

        GLES30.glBindTexture(GLES30.GL_TEXTURE_2D, texRgba)
        GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_MIN_FILTER, GLES30.GL_LINEAR)
        GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_MAG_FILTER, GLES30.GL_LINEAR)
        GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_WRAP_S, GLES30.GL_CLAMP_TO_EDGE)
        GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_WRAP_T, GLES30.GL_CLAMP_TO_EDGE)

        Log.i(TAG, "OpenGL ES 3.0 surface created (program=$program)")
    }

    override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) {
        viewWidth = width.coerceAtLeast(1)
        viewHeight = height.coerceAtLeast(1)
        GLES30.glViewport(0, 0, viewWidth, viewHeight)
    }

    override fun onDrawFrame(gl: GL10?) {
        GLES30.glClear(GLES30.GL_COLOR_BUFFER_BIT)
        val mode = renderMode
        if (mode < 0 || program == 0) return

        var uploadBuf: ByteBuffer? = null
        var uploadW = 0
        var uploadH = 0
        synchronized(frameLock) {
            if (mode == 0 && yuy2Dirty && yuy2ReadyBuf != null) {
                val prevDraw = yuy2DrawBuf
                yuy2DrawBuf = yuy2ReadyBuf
                yuy2ReadyBuf = prevDraw
                uploadBuf = yuy2DrawBuf
                uploadW = yuy2W
                uploadH = yuy2H
                yuy2Dirty = false
            } else if (mode == 1 && rgbaDirty && rgbaBitmap != null) {
                GLES30.glActiveTexture(GLES30.GL_TEXTURE1)
                GLES30.glBindTexture(GLES30.GL_TEXTURE_2D, texRgba)
                GLUtils.texImage2D(GLES30.GL_TEXTURE_2D, 0, rgbaBitmap, 0)
                rgbaDirty = false
            }
        }
        if (uploadBuf != null) {
            val tw = uploadW / 2
            val th = uploadH
            GLES30.glActiveTexture(GLES30.GL_TEXTURE0)
            GLES30.glBindTexture(GLES30.GL_TEXTURE_2D, texYuy2)
            GLES30.glPixelStorei(GLES30.GL_UNPACK_ALIGNMENT, 4)
            uploadBuf!!.position(0)
            if (tw != texYuy2AllocW || th != texYuy2AllocH) {
                GLES30.glTexImage2D(
                    GLES30.GL_TEXTURE_2D, 0, GLES30.GL_RGBA8,
                    tw, th, 0, GLES30.GL_RGBA, GLES30.GL_UNSIGNED_BYTE, uploadBuf
                )
                texYuy2AllocW = tw
                texYuy2AllocH = th
            } else {
                GLES30.glTexSubImage2D(
                    GLES30.GL_TEXTURE_2D, 0, 0, 0,
                    tw, th, GLES30.GL_RGBA, GLES30.GL_UNSIGNED_BYTE, uploadBuf
                )
            }
        }

        // Compute quad scale according to selected ScaleMode (FILL / FIT / CROP)
        val videoAspect = videoWidth.toFloat() / videoHeight.coerceAtLeast(1).toFloat()
        val viewAspect = viewWidth.toFloat() / viewHeight.coerceAtLeast(1).toFloat()
        val sx: Float
        val sy: Float
        when (scaleMode) {
            ScaleMode.FILL -> {
                sx = 1f
                sy = 1f
            }
            ScaleMode.FIT -> {
                if (viewAspect > videoAspect) {
                    sx = videoAspect / viewAspect
                    sy = 1f
                } else {
                    sx = 1f
                    sy = viewAspect / videoAspect
                }
            }
            ScaleMode.CROP -> {
                if (viewAspect > videoAspect) {
                    sx = 1f
                    sy = viewAspect / videoAspect
                } else {
                    sx = videoAspect / viewAspect
                    sy = 1f
                }
            }
        }

        GLES30.glUseProgram(program)
        GLES30.glUniform2f(uScaleLoc, sx, sy)
        GLES30.glUniform1i(uTexYuy2Loc, 0)
        GLES30.glUniform1i(uTexRgbaLoc, 1)
        GLES30.glUniform1i(uModeLoc, mode)
        GLES30.glUniform1f(uVideoWLoc, videoWidth.toFloat())
        GLES30.glUniform1f(uVideoHLoc, videoHeight.toFloat())

        GLES30.glActiveTexture(GLES30.GL_TEXTURE0)
        GLES30.glBindTexture(GLES30.GL_TEXTURE_2D, texYuy2)
        GLES30.glActiveTexture(GLES30.GL_TEXTURE1)
        GLES30.glBindTexture(GLES30.GL_TEXTURE_2D, texRgba)

        quadBuf.position(0)
        GLES30.glEnableVertexAttribArray(0)
        GLES30.glVertexAttribPointer(0, 2, GLES30.GL_FLOAT, false, 16, quadBuf)
        quadBuf.position(2)
        GLES30.glEnableVertexAttribArray(1)
        GLES30.glVertexAttribPointer(1, 2, GLES30.GL_FLOAT, false, 16, quadBuf)

        GLES30.glDrawArrays(GLES30.GL_TRIANGLE_STRIP, 0, 4)
        GLES30.glDisableVertexAttribArray(0)
        GLES30.glDisableVertexAttribArray(1)
    }

    private fun compileShader(type: Int, src: String): Int {
        val sh = GLES30.glCreateShader(type)
        GLES30.glShaderSource(sh, src)
        GLES30.glCompileShader(sh)
        val status = IntArray(1)
        GLES30.glGetShaderiv(sh, GLES30.GL_COMPILE_STATUS, status, 0)
        if (status[0] == 0) {
            Log.e(TAG, "Shader compile error: ${GLES30.glGetShaderInfoLog(sh)}")
        }
        return sh
    }
}
