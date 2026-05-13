package com.mobiletranspose

import android.Manifest
import android.app.Activity
import android.content.BroadcastReceiver
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.ServiceConnection
import android.content.pm.PackageManager
import android.media.projection.MediaProjectionManager
import android.os.Build
import android.os.Bundle
import android.os.IBinder
import android.widget.SeekBar
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AppCompatActivity
import androidx.core.content.ContextCompat
import com.mobiletranspose.databinding.ActivityMainBinding

class MainActivity : AppCompatActivity() {

    private lateinit var binding: ActivityMainBinding
    private var service: TransposeService? = null
    private var isRunning = false

    private val serviceConnection = object : ServiceConnection {
        override fun onServiceConnected(name: ComponentName, binder: IBinder) {
            service = (binder as TransposeService.LocalBinder).getService()
            service?.setSemitones(currentSemitones())
        }
        override fun onServiceDisconnected(name: ComponentName) {
            service = null
        }
    }

    private val statusReceiver = object : BroadcastReceiver() {
        override fun onReceive(context: Context, intent: Intent) {
            when (intent.getStringExtra(TransposeService.EXTRA_STATUS)) {
                TransposeService.STATUS_RUNNING -> setRunningState(true)
                TransposeService.STATUS_STOPPED -> setRunningState(false)
                TransposeService.STATUS_ERROR -> {
                    setRunningState(false)
                    binding.tvStatus.text = getString(R.string.status_error)
                }
            }
        }
    }

    private val requestPermission = registerForActivityResult(
        ActivityResultContracts.RequestPermission()
    ) { granted ->
        if (granted) requestProjection()
    }

    private val requestProjection = registerForActivityResult(
        ActivityResultContracts.StartActivityForResult()
    ) { result ->
        if (result.resultCode == Activity.RESULT_OK && result.data != null) {
            startTransposeService(result.resultCode, result.data!!)
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        binding = ActivityMainBinding.inflate(layoutInflater)
        setContentView(binding.root)

        binding.seekBar.setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
            override fun onProgressChanged(seekBar: SeekBar, progress: Int, fromUser: Boolean) {
                val semitones = progress - 6
                binding.tvSemitones.text = if (semitones > 0) "+$semitones" else "$semitones"
                service?.setSemitones(semitones)
            }
            override fun onStartTrackingTouch(seekBar: SeekBar) {}
            override fun onStopTrackingTouch(seekBar: SeekBar) {}
        })
        // initialise label
        binding.tvSemitones.text = "0"

        binding.btnToggle.setOnClickListener {
            if (isRunning) stopTranspose() else checkPermissionsAndStart()
        }
    }

    override fun onStart() {
        super.onStart()
        val filter = IntentFilter(TransposeService.ACTION_STATUS)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            registerReceiver(statusReceiver, filter, RECEIVER_NOT_EXPORTED)
        } else {
            @Suppress("UnspecifiedRegisterReceiverFlag")
            registerReceiver(statusReceiver, filter)
        }
        bindService(
            Intent(this, TransposeService::class.java),
            serviceConnection,
            Context.BIND_AUTO_CREATE
        )
    }

    override fun onStop() {
        super.onStop()
        unregisterReceiver(statusReceiver)
        unbindService(serviceConnection)
        service = null
    }

    private fun checkPermissionsAndStart() {
        if (ContextCompat.checkSelfPermission(this, Manifest.permission.RECORD_AUDIO)
            != PackageManager.PERMISSION_GRANTED
        ) {
            requestPermission.launch(Manifest.permission.RECORD_AUDIO)
        } else {
            requestProjection()
        }
    }

    private fun requestProjection() {
        val mgr = getSystemService(MEDIA_PROJECTION_SERVICE) as MediaProjectionManager
        requestProjection.launch(mgr.createScreenCaptureIntent())
    }

    private fun startTransposeService(resultCode: Int, data: Intent) {
        val intent = Intent(this, TransposeService::class.java).apply {
            action = TransposeService.ACTION_START
            putExtra(TransposeService.EXTRA_RESULT_CODE, resultCode)
            putExtra(TransposeService.EXTRA_PROJECTION_DATA, data)
            putExtra(TransposeService.EXTRA_SEMITONES, currentSemitones())
        }
        ContextCompat.startForegroundService(this, intent)
    }

    private fun stopTranspose() {
        startService(Intent(this, TransposeService::class.java).apply {
            action = TransposeService.ACTION_STOP
        })
    }

    private fun setRunningState(running: Boolean) {
        isRunning = running
        binding.btnToggle.text = getString(if (running) R.string.stop else R.string.start)
        binding.tvStatus.text = getString(
            if (running) R.string.status_running else R.string.status_idle
        )
    }

    private fun currentSemitones() = binding.seekBar.progress - 6
}
