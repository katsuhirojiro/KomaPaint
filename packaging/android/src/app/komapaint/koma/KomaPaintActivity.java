package app.komapaint.koma;

import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import java.util.ArrayDeque;
import org.qtproject.qt.android.bindings.QtActivity;

// Keep incoming VIEW grants on the activity until Qt has started. No native
// callback is made before the C++ runtime exists. Qt drains the queue on its
// GUI thread; onNewIntent also covers an already-running singleTop activity.
public class KomaPaintActivity extends QtActivity {
    private static final ArrayDeque<String> pendingViews = new ArrayDeque<>();

    private static synchronized void enqueueView(Intent intent) {
        if (intent == null || !Intent.ACTION_VIEW.equals(intent.getAction())) return;
        Uri uri = intent.getData();
        if (uri == null) return;
        String scheme = uri.getScheme();
        if (!"content".equalsIgnoreCase(scheme) && !"file".equalsIgnoreCase(scheme)) return;
        pendingViews.addLast(uri.toString());
    }

    public static synchronized String takeNextViewUri() {
        String uri = pendingViews.pollFirst();
        return uri == null ? "" : uri;
    }

    @Override
    public void onCreate(Bundle state) {
        // Re-delivery on recreation is safe: WorkspaceState de-duplicates an
        // already-open URI. It also avoids losing an intent after process death.
        enqueueView(getIntent());
        super.onCreate(state);
    }

    @Override
    public void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        enqueueView(intent);
    }
}
