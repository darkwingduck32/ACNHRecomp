from contextlib import nullcontext
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from tools.native_scene.presentation_capture import play as managed


class ManagedAssetLaunch(unittest.TestCase):
    def test_streaming_launch_passes_the_game_archive_path(self):
        with TemporaryDirectory() as directory:
            root = Path(directory)
            game, session = root / 'game', root / 'session'
            for folder in (*managed.GAME_DIRECTORIES, 'romfs/Model'):
                (game / folder).mkdir(parents=True)
            for name in ('game.ini', 'users.txt'):
                (game / name).touch()
            session.mkdir()
            (session / managed.SESSION_FILE).write_text(json.dumps(dict(
                format=1, game_directory=str(game), catalog_sha256='test-digest')), encoding='utf-8')
            player, viewer, assets = root / 'player.exe', root / 'viewer.exe', root / 'assets.nxs'
            viewer.touch()
            with patch.object(managed, 'os') as platform, patch.object(managed, 'verify_inputs'), \
                    patch.object(managed, 'read_profile', return_value={
                        'asset_sha256': 'test-digest', 'stream_clothing': True,
                    }), patch.object(managed, 'session_lock', return_value=nullcontext()), \
                    patch.object(managed, 'source_environment', return_value={}), \
                    patch.object(managed, 'supervise') as supervise:
                platform.name = 'nt'
                managed.play(game, None, session, player, viewer, assets)
            supervise.assert_called_once()
            source, command, environment, _, channel = supervise.call_args.args
            self.assertEqual(source, player)
            self.assertEqual(command, [str(viewer), str(assets), '--follow', channel, '--input', '--frustum-cull',
                                       '--shadows', '--game-assets', str(game / 'romfs')])
            self.assertEqual(environment['NX_NATIVE_SCENE_CLOTHING'], '1')
