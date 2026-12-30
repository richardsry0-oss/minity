package com.minity.engine;

import android.app.NativeActivity;
import android.content.Context;
import android.content.Intent;
import android.database.Cursor;
import android.graphics.Color;
import android.net.Uri;
import android.os.Bundle;
import android.provider.OpenableColumns;
import android.text.Editable;
import android.text.InputType;
import android.text.Selection;
import android.text.TextWatcher;
import android.view.ViewGroup;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.EditText;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.util.Locale;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * The game is native C++, but Android only shows its keyboard for a real text box.
 * So this activity adds a tiny invisible one, shows the phone's own keyboard for it,
 * and passes everything you type to the C++ code editor.
 */
public class MinityActivity extends NativeActivity {
    static { System.loadLibrary("minity"); }

    // 8 spaces that always sit in the box, so Backspace always has something to delete
    private static final String SENTINEL = "        ";
    private static final int REQ_IMPORT = 4102;
    private static final int MAX_ZIP_FILES = 64;
    private static final long MAX_FILE_BYTES = 16L * 1024L * 1024L;
    private static final long MAX_ZIP_TOTAL_BYTES = 64L * 1024L * 1024L;
    private EditText box;
    private boolean busy = false;

    /** Called with the characters you type ("\b" = Backspace, "\n" = Enter). Implemented in main.cpp. */
    public static native void nativeOnText(String s);
    /** Called for each imported model or .zyo temp file staged in cacheDir. Implemented in main.cpp. */
    public static native void nativeOnImportFile(String kind, String srcPath, String displayName);
    /** Called once an import finishes (or fails). Implemented in main.cpp. */
    public static native void nativeOnImportDone(int count, String error);

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        box = new EditText(this);
        box.setBackgroundColor(Color.TRANSPARENT);
        box.setTextColor(Color.TRANSPARENT);
        box.setCursorVisible(false);
        box.setFocusableInTouchMode(true);
        // plain text: no autocorrect, no suggestions, no capital letters added for you (code needs exact letters)
        box.setInputType(InputType.TYPE_CLASS_TEXT
                | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS
                | InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD);
        box.setImeOptions(EditorInfo.IME_FLAG_NO_EXTRACT_UI
                | EditorInfo.IME_FLAG_NO_FULLSCREEN
                | EditorInfo.IME_ACTION_NONE);
        busy = true;
        box.setText(SENTINEL);
        box.setSelection(SENTINEL.length());
        busy = false;

        box.addTextChangedListener(new TextWatcher() {
            @Override public void beforeTextChanged(CharSequence s, int start, int count, int after) {}

            @Override public void onTextChanged(CharSequence s, int start, int before, int count) {
                if (busy) return;
                StringBuilder out = new StringBuilder();
                for (int i = 0; i < before; i++) out.append('\b');             // deleted characters
                if (count > 0) out.append(s.subSequence(start, start + count)); // typed characters
                if (out.length() > 0) nativeOnText(out.toString());
            }

            @Override public void afterTextChanged(Editable e) {
                if (busy || e.toString().equals(SENTINEL)) return;
                busy = true;
                e.replace(0, e.length(), SENTINEL);
                Selection.setSelection(e, e.length());
                busy = false;
            }
        });
        box.setOnEditorActionListener((v, actionId, event) -> {
            nativeOnText("\n");
            return true;
        });

        addContentView(box, new ViewGroup.LayoutParams(2, 2));
    }

    /** Called from C++: bring up the phone's keyboard. */
    public void showKeyboard() {
        runOnUiThread(() -> {
            box.requestFocus();
            InputMethodManager imm = (InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE);
            if (imm != null) imm.showSoftInput(box, InputMethodManager.SHOW_FORCED);
        });
    }

    /** Called from C++: hide it again. */
    public void hideKeyboard() {
        runOnUiThread(() -> {
            InputMethodManager imm = (InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE);
            if (imm != null) imm.hideSoftInputFromWindow(box.getWindowToken(), 0);
            box.clearFocus();
        });
    }

    /** Called from C++: open Android's document picker for supported model and zip files. */
    public void openImportPicker() {
        runOnUiThread(() -> {
            Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            intent.addCategory(Intent.CATEGORY_OPENABLE);
            intent.setType("*/*");
            try {
                startActivityForResult(intent, REQ_IMPORT);
            } catch (Exception e) {
                nativeOnImportDone(0, "No file picker available");
            }
        });
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        if (requestCode != REQ_IMPORT) {
            super.onActivityResult(requestCode, resultCode, data);
            return;
        }
        if (resultCode != RESULT_OK || data == null || data.getData() == null) return;
        final Uri uri = data.getData();
        new Thread(() -> handleImportUri(uri)).start();
    }

    private String queryDisplayName(Uri uri) {
        String name = null;
        try (Cursor c = getContentResolver().query(uri, new String[]{OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (c != null && c.moveToFirst()) name = c.getString(0);
        } catch (Exception ignored) {}
        if (name == null || name.isEmpty()) name = uri.getLastPathSegment();
        if (name == null || name.isEmpty()) return "import";
        return name;
    }

    private static String safeBaseName(String raw) {
        String s = raw.replace('\\', '/');
        int slash = s.lastIndexOf('/');
        if (slash >= 0) s = s.substring(slash + 1);
        StringBuilder out = new StringBuilder();
        for (int i = 0; i < s.length(); i++) {
            char ch = s.charAt(i);
            if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                (ch >= '0' && ch <= '9') || ch == '.' || ch == '_' || ch == '-') {
                out.append(ch);
            } else {
                out.append('_');
            }
        }
        String res = out.toString();
        while (res.startsWith(".")) res = res.substring(1);
        return res.isEmpty() ? "asset" : res;
    }

    private static long copyBounded(InputStream in, File dst, long maxBytes) throws IOException {
        long total = 0;
        byte[] buf = new byte[8192];
        try (FileOutputStream out = new FileOutputStream(dst)) {
            int n;
            while ((n = in.read(buf)) > 0) {
                total += n;
                if (total > maxBytes) throw new IOException("File too large");
                out.write(buf, 0, n);
            }
        }
        return total;
    }

    private void handleImportUri(Uri uri) {
        File stage = new File(getCacheDir(), "imports");
        if (!stage.exists() && !stage.mkdirs()) {
            nativeOnImportDone(0, "Could not create temp folder");
            return;
        }
        String rawName = queryDisplayName(uri);
        String low = rawName.toLowerCase(Locale.ROOT);
        long stamp = System.currentTimeMillis();

        if (isModelName(low)) {
            String safe = safeBaseName(rawName);
            File out = new File(stage, stamp + "_" + safe);
            try (InputStream in = getContentResolver().openInputStream(uri)) {
                if (in == null) { nativeOnImportDone(0, "Could not open file"); return; }
                copyBounded(in, out, MAX_FILE_BYTES);
            } catch (Exception e) {
                out.delete();
                nativeOnImportDone(0, "Import failed: " + e.getMessage());
                return;
            }
            nativeOnImportFile(low.endsWith(".glb") ? "glb" : "model", out.getAbsolutePath(), safe);
            nativeOnImportDone(1, "");
            return;
        }

        if (low.endsWith(".zip")) {
            int count = 0;
            long totalBytes = 0;
            try (InputStream raw = getContentResolver().openInputStream(uri)) {
                if (raw == null) { nativeOnImportDone(0, "Could not open zip"); return; }
                try (ZipInputStream zis = new ZipInputStream(raw)) {
                    ZipEntry entry;
                    while ((entry = zis.getNextEntry()) != null) {
                        if (entry.isDirectory()) { zis.closeEntry(); continue; }
                        String ename = entry.getName().replace('\\', '/');
                        if (ename.startsWith("/") || ename.contains("..")) { zis.closeEntry(); continue; }
                        String safe = safeBaseName(ename);
                        String elow = safe.toLowerCase(Locale.ROOT);
                        String kind = isModelName(elow) ? (elow.endsWith(".glb") ? "glb" : "model") : (elow.endsWith(".zyo") ? "zyo" : null);
                        if (kind == null) { zis.closeEntry(); continue; }
                        if (count >= MAX_ZIP_FILES) { zis.closeEntry(); break; }

                        long remaining = MAX_ZIP_TOTAL_BYTES - totalBytes;
                        long limit = Math.min(MAX_FILE_BYTES, remaining);
                        if (limit <= 0) { zis.closeEntry(); break; }

                        File out = new File(stage, stamp + "_" + count + "_" + safe);
                        try {
                            long wrote = copyBounded(zis, out, limit);
                            totalBytes += wrote;
                            nativeOnImportFile(kind, out.getAbsolutePath(), safe);
                            count++;
                        } catch (IOException ex) {
                            out.delete();
                            throw ex;
                        } finally {
                            zis.closeEntry();
                        }
                    }
                }
            } catch (Exception e) {
                nativeOnImportDone(count, "Zip import failed: " + e.getMessage());
                return;
            }
            nativeOnImportDone(count, count == 0 ? "No supported model or .zyo files in zip" : "");
            return;
        }

        nativeOnImportDone(0, "Pick a .glb, .obj, .fbx, or .zip file");
    }

    private static boolean isModelName(String name) {
        return name.endsWith(".glb") || name.endsWith(".obj") || name.endsWith(".fbx");
    }
}
