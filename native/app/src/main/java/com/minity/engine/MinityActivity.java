package com.minity.engine;

import android.app.NativeActivity;
import android.content.Context;
import android.graphics.Color;
import android.os.Bundle;
import android.text.Editable;
import android.text.InputType;
import android.text.Selection;
import android.text.TextWatcher;
import android.view.ViewGroup;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.EditText;

/**
 * The game is native C++, but Android only shows its keyboard for a real text box.
 * So this activity adds a tiny invisible one, shows the phone's own keyboard for it,
 * and passes everything you type to the C++ code editor.
 */
public class MinityActivity extends NativeActivity {
    static { System.loadLibrary("minity"); }

    // 8 spaces that always sit in the box, so Backspace always has something to delete
    private static final String SENTINEL = "        ";
    private EditText box;
    private boolean busy = false;

    /** Called with the characters you type ("\b" = Backspace, "\n" = Enter). Implemented in main.cpp. */
    public static native void nativeOnText(String s);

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
}
