import importlib.util
import sys
import tempfile
import unittest
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'scripts/release'))
import stage

class PackagingTests(unittest.TestCase):
    def test_allowlist_excludes_private_files(self):
        with tempfile.TemporaryDirectory() as temp:
            root=Path(temp)
            binary=root/'Guipper'; binary.write_bytes(b'test executable')
            output=stage.stage(root/'package',binary)
            self.assertFalse((output/'data/settings.xml').exists())
            self.assertFalse((output/'data/midi_keymap.xml').exists())
            self.assertFalse((output/'data/font/consola.ttf').exists())
            self.assertFalse((output/'data/savefiles/blobslocos.xml').exists())
            self.assertTrue((output/'data/distribution.marker').exists())
            self.assertTrue((output/'data/savefiles/examples/03-mix.xml').exists())
            self.assertTrue((output/'licenses/OFL-Montserrat.txt').exists())
            self.assertTrue((output/'licenses/OFL-Overpass.txt').exists())
            for asset in ('font/Overpass-Regular.ttf', 'font/Overpass-SemiBold.ttf',
                          'shaders/private/transition_catalog.frag'):
                self.assertTrue((output/'data'/asset).is_file(), asset)
            effects = output/'data/shaders/imageprocessing'
            for name in ('asciishader', 'edges', 'lighting3D', 'feedbacklimitdisplace4'):
                shader = effects/(name+'.frag')
                self.assertEqual(shader.read_bytes(), (ROOT/'bin/data/shaders/imageprocessing'/shader.name).read_bytes())
            self.assertTrue((output/'data/shaders/common.frag').is_file())
            self.assertTrue((output/'data/shaders/default.vert').is_file())
            self.assertFalse((output/'data/shaders/contrib').exists())
            with self.assertRaises(ValueError): stage.stage(output,binary)

if __name__=='__main__': unittest.main()
