"""Structural guardrails only; these do not replace on-device picker/intent tests."""
from pathlib import Path
import unittest
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[2]
ANDROID = "{http://schemas.android.com/apk/res/android}"


class KomaAndroidContract(unittest.TestCase):
    def test_external_view_registration(self):
        manifest = ET.parse(ROOT / 'packaging/android/AndroidManifest.xml').getroot()
        activity = manifest.find('./application/activity')
        self.assertIsNotNone(activity)
        self.assertEqual(activity.get(ANDROID + 'name'), 'app.komapaint.koma.KomaPaintActivity')
        filters = activity.findall('intent-filter')
        view = next((f for f in filters if any(a.get(ANDROID + 'name') == 'android.intent.action.VIEW'
                                                   for a in f.findall('action'))), None)
        self.assertIsNotNone(view)
        categories = {e.get(ANDROID + 'name') for e in view.findall('category')}
        self.assertTrue({'android.intent.category.DEFAULT', 'android.intent.category.BROWSABLE'} <= categories)
        self.assertTrue({'content', 'file'} <= {e.get(ANDROID + 'scheme') for e in view.findall('data')})
        self.assertIn('*/*', {e.get(ANDROID + 'mimeType') for e in view.findall('data')})

    def test_picker_still_routes_selected_uri_into_workspace(self):
        qml = (ROOT / 'ui/workspaces/MainWindow.qml').read_text(encoding='utf8')
        self.assertIn('id: openImageDialog', qml)
        self.assertIn('onAccepted: Workspace.openPath(selectedFile.toString())', qml)
        self.assertIn('? [qsTr("All files (*)")]', qml)
        activity = (ROOT / 'packaging/android/src/app/komapaint/koma/KomaPaintActivity.java').read_text(encoding='utf8')
        self.assertIn('enqueueView(getIntent())', activity)
        self.assertIn('enqueueView(intent)', activity)
        self.assertIn('takeNextViewUri()', activity)


if __name__ == '__main__':
    unittest.main()
