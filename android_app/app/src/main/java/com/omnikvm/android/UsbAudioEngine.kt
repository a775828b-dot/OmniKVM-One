package com.omnikvm.android

import android.annotation.SuppressLint
import android.content.Context
import android.media.AudioAttributes
import android.media.AudioDeviceInfo
import android.media.AudioFormat
import android.media.AudioManager
import android.media.AudioRecord
import android.media.AudioTrack
import android.media.MediaRecorder
import android.os.Build
import android.util.Log
import java.util.concurrent.atomic.AtomicBoolean

/**
 * Low-latency 48kHz stereo USB HDMI Audio passthrough for OmniKVM-One (MS2130 UAC interface).
 * Because UvcVideoEngine never claims USB Audio interfaces (class 1), Android's kernel
 * snd-usb-audio driver exposes MS2130 as AudioDeviceInfo.TYPE_USB_DEVICE for clean AudioRecord capture.
 */
class UsbAudioEngine(private val context: Context) {

    companion object {
        private const val TAG = "OmniKVM-Audio"
        private const val SAMPLE_RATE = 48000
    }

    private val running = AtomicBoolean(false)
    private var worker: Thread? = null

    fun isRunning(): Boolean = running.get()

    fun findUsbAudioInput(): AudioDeviceInfo? {
        val am = context.getSystemService(Context.AUDIO_SERVICE) as AudioManager
        val inputs = am.getDevices(AudioManager.GET_DEVICES_INPUTS)
        inputs.forEach { d ->
            Log.d(TAG, "Audio input: id=${d.id} type=${d.type} name=${d.productName}")
        }
        val usbInputs = inputs.filter {
            it.type == AudioDeviceInfo.TYPE_USB_DEVICE ||
                it.type == AudioDeviceInfo.TYPE_USB_HEADSET ||
                it.type == AudioDeviceInfo.TYPE_USB_ACCESSORY
        }
        return usbInputs.firstOrNull {
            val n = it.productName?.toString()?.uppercase() ?: ""
            n.contains("USB3") || n.contains("MS2130") || n.contains("C1") || n.contains("HDMI") || n.contains("VIDEO")
        } ?: usbInputs.firstOrNull()
    }

    @SuppressLint("MissingPermission")
    fun start(): Boolean {
        if (running.get()) return true
        val usbIn = findUsbAudioInput()
        if (usbIn == null) {
            Log.w(TAG, "No USB audio input device found")
            return false
        }

        val minRecBuf = AudioRecord.getMinBufferSize(
            SAMPLE_RATE,
            AudioFormat.CHANNEL_IN_STEREO,
            AudioFormat.ENCODING_PCM_16BIT,
        )
        val minPlayBuf = AudioTrack.getMinBufferSize(
            SAMPLE_RATE,
            AudioFormat.CHANNEL_OUT_STEREO,
            AudioFormat.ENCODING_PCM_16BIT,
        )
        if (minRecBuf <= 0 || minPlayBuf <= 0) {
            Log.e(TAG, "Invalid audio buffer sizes rec=$minRecBuf play=$minPlayBuf")
            return false
        }

        val recFormat = AudioFormat.Builder()
            .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
            .setSampleRate(SAMPLE_RATE)
            .setChannelMask(AudioFormat.CHANNEL_IN_STEREO)
            .build()

        val recorder = try {
            AudioRecord.Builder()
                .setAudioSource(MediaRecorder.AudioSource.UNPROCESSED)
                .setAudioFormat(recFormat)
                .setBufferSizeInBytes(maxOf(minRecBuf * 2, 7680))
                .build()
        } catch (_: Throwable) {
            AudioRecord.Builder()
                .setAudioSource(MediaRecorder.AudioSource.DEFAULT)
                .setAudioFormat(recFormat)
                .setBufferSizeInBytes(maxOf(minRecBuf * 2, 7680))
                .build()
        }

        if (recorder.state != AudioRecord.STATE_INITIALIZED) {
            Log.e(TAG, "AudioRecord failed to initialize")
            recorder.release()
            return false
        }
        recorder.preferredDevice = usbIn

        val playAttrs = AudioAttributes.Builder()
            .setUsage(AudioAttributes.USAGE_MEDIA)
            .setContentType(AudioAttributes.CONTENT_TYPE_MOVIE)
            .build()
        val playFormat = AudioFormat.Builder()
            .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
            .setSampleRate(SAMPLE_RATE)
            .setChannelMask(AudioFormat.CHANNEL_OUT_STEREO)
            .build()

        val trackBuilder = AudioTrack.Builder()
            .setAudioAttributes(playAttrs)
            .setAudioFormat(playFormat)
            .setBufferSizeInBytes(maxOf(minPlayBuf, 7680))
            .setTransferMode(AudioTrack.MODE_STREAM)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            trackBuilder.setPerformanceMode(AudioTrack.PERFORMANCE_MODE_LOW_LATENCY)
        }
        val track = trackBuilder.build()
        if (track.state != AudioTrack.STATE_INITIALIZED) {
            Log.e(TAG, "AudioTrack failed to initialize")
            recorder.release()
            track.release()
            return false
        }

        running.set(true)
        worker = Thread({
            val chunk = ShortArray(960) // 10ms stereo @ 48kHz
            try {
                android.os.Process.setThreadPriority(android.os.Process.THREAD_PRIORITY_URGENT_AUDIO)
                recorder.startRecording()
                track.play()
                Log.i(TAG, "USB HDMI audio passthrough started from '${usbIn.productName}' @ ${SAMPLE_RATE}Hz")
                while (running.get()) {
                    val read = recorder.read(chunk, 0, chunk.size, AudioRecord.READ_BLOCKING)
                    if (read > 0) {
                        track.write(chunk, 0, read, AudioTrack.WRITE_BLOCKING)
                    } else if (read < 0) {
                        Log.w(TAG, "AudioRecord read error: $read")
                        break
                    }
                }
            } catch (t: Throwable) {
                Log.e(TAG, "Audio loop error: ${t.message}")
            } finally {
                running.set(false)
                try { recorder.stop() } catch (_: Throwable) {}
                try { recorder.release() } catch (_: Throwable) {}
                try { track.stop() } catch (_: Throwable) {}
                try { track.release() } catch (_: Throwable) {}
                Log.i(TAG, "USB HDMI audio passthrough stopped")
            }
        }, "OmniKVM-Audio").apply { start() }
        return true
    }

    fun stop() {
        running.set(false)
        worker?.let {
            try { it.join(400) } catch (_: InterruptedException) {}
        }
        worker = null
    }
}
