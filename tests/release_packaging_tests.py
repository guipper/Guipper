import importlib.util
import sys
import tempfile
import unittest
from pathlib import Path
from zipfile import ZipFile

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'scripts/release'))
import stage
import shader_pack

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
            self.assertFalse((output/'data/shaders/contrib/notworking').exists())
            with self.assertRaises(ValueError): stage.stage(output,binary)

    def test_windows_library_and_existing_install_repair(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            binary = root/'Guipper.exe'
            binary.write_bytes(b'test executable')
            bundle = stage.stage(root/'bundle', binary)
            archive = root/'shaders.zip'
            shader_pack.pack(bundle, archive)
            with ZipFile(archive) as pack:
                files = set(pack.namelist()) - {'LICENSE.txt', 'THIRD_PARTY.md'}
                for name in ('imageprocessing/transform', 'imageprocessing/kaleidoscope',
                             'imageprocessing/mirrorquad', 'imageprocessing/rotatecolor',
                             'generative/solidcolor', 'generative/soul_torus', 'generative/tunel',
                             'blending/mix', 'blending/mixdisplace', 'blending/allblendingmodesinoneshader',
                             'contrib/starnest'):
                    self.assertIn('shaders/' + name + '.frag', files)
                self.assertEqual(files, {
                    file.relative_to(bundle/'data').as_posix()
                    for folder in shader_pack.FOLDERS
                    for file in (bundle/'data/shaders'/folder).glob('*.frag')
                })
                self.assertGreaterEqual(len(files), 288)
                for name in files:
                    self.assertEqual(pack.read(name), (ROOT/'bin/data'/name).read_bytes())
            (bundle/'data/shaders/imageprocessing/transform.frag').write_bytes(b'changed')
            with self.assertRaisesRegex(ValueError, 'differs'):
                shader_pack.pack(bundle, root/'changed.zip')

if __name__=='__main__': unittest.main()
