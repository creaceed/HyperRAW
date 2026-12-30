package com.creaceed.hyperraw.sample

import android.app.Activity
import android.content.Intent
import android.graphics.Bitmap
import android.net.Uri
import android.os.Bundle
import android.view.View
import android.widget.TextView
import android.widget.Button
import android.widget.LinearLayout
import android.widget.ImageView
import android.widget.ScrollView
import com.creaceed.hyperraw.HyperRaw
import java.util.concurrent.CancellationException
import java.util.concurrent.Executors

/** Platform document picker: no new dependencies or storage permissions. */
@Suppress("DEPRECATION")
class MainActivity : Activity() {
    private val worker = Executors.newSingleThreadExecutor()
    private var request: InspectionRequest? = null
    private var selectedUri: Uri? = null
    private var previewBitmap: Bitmap? = null
    private var closed = false
    private lateinit var status: TextView
    private lateinit var details: TextView
    private lateinit var previewStatus: TextView
    private lateinit var preview: ImageView
    private lateinit var smoke: Button

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)

        val content = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            val padding = (16 * resources.displayMetrics.density).toInt()
            setPadding(padding, padding, padding, padding)
        }
        fun text(size: Float) = TextView(this).apply {
            textSize = size
            setTextIsSelectable(true)
            content.addView(this)
        }
        text(14f).text = getString(R.string.native_version, HyperRaw.nativeVersion())
        content.addView(Button(this).apply {
            text = getString(R.string.open_file)
            setOnClickListener {
                val intent = Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
                    addCategory(Intent.CATEGORY_OPENABLE)
                    type = "*/*" // Providers may not recognize HyperRAW's MIME type.
                    addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION)
                }
                try { startActivityForResult(intent, OPEN_DOCUMENT) }
                catch (e: Exception) { status.text = "File picker unavailable: ${e.message}" }
            }
        })
        smoke = Button(this).apply { text = getString(R.string.run_smoke_tests) }
        content.addView(smoke)
        status = text(18f).apply { text = getString(R.string.choose_file) }
        previewStatus = text(14f)
        preview = ImageView(this).apply {
            adjustViewBounds = true
            scaleType = ImageView.ScaleType.FIT_CENTER
            contentDescription = getString(R.string.embedded_preview)
            visibility = View.GONE
        }
        content.addView(preview, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT,
            LinearLayout.LayoutParams.WRAP_CONTENT))
        details = text(14f)
        setContentView(ScrollView(this).apply { addView(content) })
        smoke.setOnClickListener { runSmokeTests() }
        selectedUri = savedInstanceState?.getString(SELECTED_URI)?.let(Uri::parse)
        selectedUri?.let(::inspect)
    }

    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode != OPEN_DOCUMENT || resultCode != RESULT_OK) return
        val uri = data?.data ?: return // Cancellation preserves the existing display.
        val previous = selectedUri
        if (data.flags and Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION != 0) {
            try { contentResolver.takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION) }
            catch (_: SecurityException) { /* The temporary grant can still work. */ }
        }
        if (previous != null && previous != uri) {
            try { contentResolver.releasePersistableUriPermission(previous, Intent.FLAG_GRANT_READ_URI_PERMISSION) }
            catch (_: SecurityException) { /* It may only have had a temporary grant. */ }
        }
        selectedUri = uri
        inspect(uri)
    }

    private fun begin(message: String): InspectionRequest {
        request?.cancel()
        return InspectionRequest().also {
            request = it
            clearPreview()
            status.text = message
            previewStatus.text = ""
            details.text = ""
            smoke.isEnabled = false
        }
    }

    private fun inspect(uri: Uri) {
        val token = begin(getString(R.string.loading_file))
        val context = applicationContext
        worker.execute {
            try {
                val result = FileInspector.inspect(context, uri, token)
                runOnUiThread {
                    if (closed || request !== token) { result.preview?.recycle(); return@runOnUiThread }
                    status.text = result.summary
                    details.text = result.frames
                    previewStatus.text = result.previewStatus
                    previewBitmap = result.preview
                    preview.setImageBitmap(result.preview)
                    preview.visibility = if (result.preview != null) View.VISIBLE else View.GONE
                    smoke.isEnabled = true
                }
            } catch (_: CancellationException) {
                // Do not publish stale results/errors to a replaced or destroyed screen.
            } catch (e: Exception) {
                showError(token, "Could not inspect document: ${e.message ?: e.javaClass.simpleName}")
            } catch (_: OutOfMemoryError) {
                showError(token, "Could not inspect document: insufficient memory")
            }
        }
    }

    private fun runSmokeTests() {
        selectedUri = null
        val token = begin("Running library smoke tests…")
        val directory = java.io.File(cacheDir, "hyperraw-smoke")
        val context = applicationContext
        worker.execute {
            try {
                token.checkActive()
                val result = LibrarySmokeTest.run(directory) + "\n\n" + InspectorSmokeTest.run(context)
                runOnUiThread {
                    if (!closed && request === token) { status.text = result; smoke.isEnabled = true }
                }
            } catch (_: CancellationException) {
            } catch (e: Exception) {
                showError(token, "Smoke tests failed: $e")
            } catch (e: AssertionError) {
                showError(token, "Smoke tests failed: $e")
            } catch (_: OutOfMemoryError) {
                showError(token, "Smoke tests failed: insufficient memory")
            }
        }
    }

    private fun showError(token: InspectionRequest, message: String) = runOnUiThread {
        if (!closed && request === token) { status.text = message; smoke.isEnabled = true }
    }

    private fun clearPreview() {
        preview.setImageDrawable(null)
        preview.visibility = View.GONE
        // Drop ownership, rather than recycling a Bitmap still queued for rendering.
        previewBitmap = null
    }

    override fun onSaveInstanceState(outState: Bundle) {
        selectedUri?.let { outState.putString(SELECTED_URI, it.toString()) }
        super.onSaveInstanceState(outState)
    }

    override fun onDestroy() {
        closed = true
        request?.cancel()
        clearPreview()
        worker.shutdown() // A synchronous native call must finish safely.
        super.onDestroy()
    }

    private companion object {
        const val OPEN_DOCUMENT = 1
        const val SELECTED_URI = "selectedDocument"
    }
}
