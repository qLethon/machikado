# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy", "requests"]
# ///
import hashlib
import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import requests

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import district_sources as sources


class SurveyMeshTest(unittest.TestCase):
    def test_numazu_includes_middle_mesh_and_crosses_second_order_boundary(self):
        location = sources.Location(35.087109375, 138.8560546875)
        third, tiles = sources.survey_meshes(location.bounds(520))
        self.assertEqual(third, ['52384698', '52385608', '52385618'])
        self.assertIn('523856', tiles)
        self.assertIn('523846', tiles)

    def test_one_request_retains_coarse_ground_and_latest_split_files(self):
        # An area wholly inside the southwestern eighth-mesh of 52385608.
        location = sources.Location((4210 + .06) / 120, 100 + (3108 + .06) / 80)
        def item(code, url):
            return {'code': code, 'url': url}

        cities = [
            {'cityCode': 'A', 'year': '2024', 'files': {
                'bldg': [item('52385608', 'new'), item('52385608', 'split')],
                'dem': [item('523856', 'coarse'), item('52385608111', 'local'), item('523856084', 'outside')]}},
            {'cityCode': 'B', 'year': '2022', 'files': {'bldg': [item('52385608', 'neighbour')]}},
            {'cityCode': 'A', 'year': '2021', 'files': {'bldg': [item('52385608', 'old')]}},
        ]

        def fetch(url, path, refresh):
            self.assertIn('/m:52385608?', url)
            path.parent.mkdir(parents=True)
            path.write_text(json.dumps({'cities': cities}), encoding='utf-8')

        with tempfile.TemporaryDirectory() as folder, patch.object(sources, 'CACHE', Path(folder)):
            with patch.object(sources, 'fetch', side_effect=fetch) as call:
                files = sources.survey_files(location, 1, ('dem', 'bldg'))
            self.assertEqual(call.call_count, 1)
            self.assertEqual({f.url for f in files['bldg']}, {'new', 'split', 'neighbour'})
            self.assertEqual({f.url for f in files['dem']}, {'coarse', 'local'})

    def test_offline_can_still_use_previous_bbox_cache(self):
        location = sources.Location(35.087109375, 138.8560546875)
        bbox = ','.join(f'{v:.9f}' for v in location.bounds(520))
        old_url = f'https://api.plateauview.mlit.go.jp/datacatalog/citygml/r:{bbox}?types=bldg'
        data = {'cities': [{'cityCode': 'A', 'year': '2024', 'files': {
            'bldg': [{'code': '52384698', 'url': 'cached.gml'}]}}]}
        with tempfile.TemporaryDirectory() as folder, patch.object(sources, 'CACHE', Path(folder)):
            old = Path(folder) / 'catalog' / (hashlib.sha256(old_url.encode()).hexdigest() + '.json')
            old.parent.mkdir()
            old.write_text(json.dumps(data), encoding='utf-8')
            with patch.object(sources, 'fetch', side_effect=requests.ConnectionError()):
                files = sources.survey_files(location, 520, ('bldg',))
            self.assertEqual([s.url for s in files['bldg']], ['cached.gml'])


if __name__ == '__main__':
    unittest.main()
