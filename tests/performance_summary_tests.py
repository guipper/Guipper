#!/usr/bin/env python3
"""CPU-only tests for protocol coverage and nonselective performance summaries."""
import json
from pathlib import Path
import tempfile
import unittest

import summarize_performance as perf


def native_metric(value=16.0, count=18000, frames=None, last_ms=300000):
    # A small retained ring keeps fixtures fast; whole-run counters remain exact.
    frames = list(range(17841, 18001)) if frames is None else list(frames)
    return {'count': count, 'retained': len(frames), 'mean_ms': value,
            'p50_ms': value, 'p95_ms': value, 'p99_ms': value, 'max_ms': value,
            'over_33ms': count if value > 33 else 0,
            'over_100ms': count if value > 100 else 0,
            'samples_time_frame_ms': [[last_ms-(len(frames)-1-index)*16, frame, value]
                                     for index, frame in enumerate(frames)]}


def fixture_report(seconds=300, optimized=False):
    frames = native_metric(seconds*1000/18000, last_ms=seconds*1000)
    metrics = {'frame.interval': frames}
    for name in perf.CORE[1:]:
        metrics[name] = native_metric(2, last_ms=seconds*1000)
    for event in perf.EVENTS:
        metrics[event] = native_metric(.1, count=30, frames=range(17850,17970,4), last_ms=seconds*1000)
    if optimized:
        metrics['cue.ready_wait_ms'] = native_metric(150, count=30, frames=range(17851,17971,4), last_ms=seconds*1000)
    return {'schema': 1, 'metadata': {'renderer': 'Fixture GPU', 'gl_version': '3.2',
                                     'width':1920,'height':1080},
            'metrics': metrics, 'gpu_timing':'asynchronous GL_TIME_ELAPSED',
            'gpu_samples_dropped':0, 'percentile_window':'small test ring'}


def fixture_lane(path, scenes=None, seconds=300, repeat=3, optimized=False):
    path.mkdir()
    scenes = list(perf.SCENES) if scenes is None else scenes
    manifest = {'seconds':seconds,'warmup':30,'repeat':repeat,'actions':'panels',
                'scenes':scenes,'full_protocol':True,'sha256':'fixture-only'}
    (path/'manifest.json').write_text(json.dumps(manifest))
    for scene in scenes:
        for repetition in range(1,repeat+1):
            stem = f'{Path(scene).stem}-{repetition}'
            (path/f'{stem}.json').write_text(json.dumps(fixture_report(seconds, optimized)))
            (path/f'{stem}.log').write_text(f'complete scene={scene} actions=120\n')
    return path


class AggregationTests(unittest.TestCase):
    def test_nearest_rank_and_all_outliers(self):
        self.assertEqual(perf.sample_summary([1,2,3,4,5])['p95_ms'],5)
        runs = [{'repetition':n, 'metrics':{'event':perf.sample_summary([value])}}
                for n,value in enumerate([10,20,300],1)]
        result = perf.aggregate(runs,'event',3)
        self.assertEqual(result['p95_ms'],{'median':20,'min':10,'max':300})
        self.assertEqual(result['over_100ms']['total'],1)
        self.assertEqual(result['count']['total'],3)
        self.assertIsNone(perf.aggregate(runs,'absent',3))

    def test_windows_are_cpu_only_following_separate_and_deduplicated(self):
        metrics = {'frame.interval':native_metric(frames=range(10,16),count=6),
                   'event.import.open':native_metric(.1,count=2,frames=[10,11]),
                   'event.cue.open':native_metric(.1,count=1,frames=[11]),
                   'gpu.draw':native_metric(999,count=1,frames=[11])}
        for sample in metrics['frame.interval']['samples_time_frame_ms']:
            sample[2] = {10:101,11:10,12:20,13:110,14:30,15:40}[sample[1]]
        derived,coverage = perf.event_windows(metrics)
        self.assertEqual(derived['window.event.import.open.frames']['count'],5)
        self.assertEqual(derived['window.event.import.open.following_frames']['count'],4)
        self.assertEqual(derived['window.event.import.open.following_frames']['over_100ms'],1)
        self.assertEqual(derived['window.all_events.frames']['count'],5)
        self.assertEqual(derived['window.all_events.frames']['max_ms'],110)
        self.assertEqual(derived['window.event.import.open.max_per_event']['count'],2)
        self.assertEqual(coverage['event.import.open']['complete_windows'],2)
        self.assertEqual(coverage['event.import.open']['offsets']['0']['max_ms'],101)

    def test_missing_window_is_visible_and_not_zero(self):
        metrics = {'frame.interval':native_metric(frames=[10],count=1),
                   'event.import.close':native_metric(.1,count=2,frames=[10,20])}
        derived,coverage = perf.event_windows(metrics)
        self.assertNotIn('window.event.import.close.following_frames',derived)
        self.assertEqual(coverage['event.import.close']['complete_windows'],0)
        self.assertEqual(coverage['event.import.close']['partial_or_missing_windows'],2)
        self.assertEqual(coverage['event.import.close']['events_without_following_interval'],2)

    def test_invalid_metric_never_treated_as_zero(self):
        for field,value in [('count',-1),('p95_ms',float('nan')),('retained',1.2)]:
            metric = native_metric()
            metric[field] = value
            self.assertIsNotNone(perf.metric_problem(metric))
        metric = native_metric()
        metric['samples_time_frame_ms'][0][1] = 1.5
        self.assertIsNotNone(perf.metric_problem(metric))


class ProtocolTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(prefix='guipper-summary-tests-')
        self.root = Path(self.tmp.name)
        self.before = fixture_lane(self.root/'before')
        self.after = fixture_lane(self.root/'after', optimized=True)

    def tearDown(self):
        self.tmp.cleanup()

    def mutate(self, lane, filename, action):
        path=lane/filename
        document=json.loads(path.read_text())
        action(document)
        path.write_text(json.dumps(document))

    def test_complete_protocol_reports_every_repetition_and_scene(self):
        summary=perf.summarize(self.before,self.after)
        self.assertTrue(summary['protocol']['full'])
        self.assertTrue(summary['protocol']['frame_criterion_passed'])
        self.assertEqual(len(summary['scenes']),4)
        self.assertTrue(all(scene['before_runs']==3 and scene['after_runs']==3 for scene in summary['scenes']))
        self.assertEqual(summary['before']['available_runs'],12)
        rendered=perf.markdown(summary)
        self.assertIn('COMPLETO',rendered)
        self.assertIn('Ventanas completas/retenidas',rendered)
        self.assertIn('90/90',rendered)
        # The compact output retains all individual run stats and explicit ring limits.
        self.assertEqual(len(summary['after']['runs']),12)
        self.assertTrue(summary['after']['warnings'])

    def test_one_scene_manifest_true_is_not_full(self):
        single=fixture_lane(self.root/'single',scenes=[perf.SCENES[0]])
        summary=perf.summarize(single,single)
        self.assertTrue(summary['before']['complete'])
        self.assertFalse(summary['protocol']['full'])
        self.assertIsNone(summary['protocol']['frame_criterion_passed'])
        self.assertTrue(any('declaration' in warning for warning in summary['before']['warnings']))
        self.assertIn('No se evalúa aceptación',perf.markdown(summary))

    def test_missing_report_and_unexpected_report_block_full_protocol(self):
        (self.after/'synthetic50-2.json').unlink()
        (self.after/'unplanned-1.json').write_text('{}')
        summary=perf.summarize(self.before,self.after)
        self.assertFalse(summary['protocol']['full'])
        self.assertEqual(summary['after']['missing_runs'],['synthetic50-2'])
        self.assertEqual(summary['after']['unexpected_reports'],['unplanned-1.json'])
        self.assertEqual(summary['scenes'][0]['after_runs'],2)

    def test_full_optimized_run_requires_ready_for_every_cue_opening(self):
        # All action callbacks and completion logs exist, but one CUE fails to
        # prepare and another run omits readiness metrics entirely.
        self.mutate(self.after,'synthetic50-1.json',
                    lambda r:r['metrics'].update({'cue.ready_wait_ms':native_metric(150,count=29,frames=range(29))}))
        self.mutate(self.after,'synthetic50-2.json',
                    lambda r:r['metrics'].pop('cue.ready_wait_ms'))
        # Duplicate readiness responses are also invalid, not a success signal.
        self.mutate(self.after,'synthetic50-3.json',
                    lambda r:r['metrics'].update({'cue.ready_wait_ms':native_metric(150,count=31,frames=range(31))}))
        summary=perf.summarize(self.before,self.after)
        self.assertTrue(summary['before']['full_protocol'])
        self.assertFalse(summary['after']['complete'])
        self.assertFalse(summary['protocol']['full'])
        self.assertIsNone(summary['protocol']['frame_criterion_passed'])
        issues=[item for item in summary['after']['issues'] if item['code']=='cue_readiness']
        self.assertEqual(len(issues),3)
        self.assertTrue(any('metric absent' in item['message'] for item in issues))
        self.assertIn('CUE did not confirm readiness',perf.markdown(summary))

    def test_mismatched_protocol_does_not_offer_percent_improvement(self):
        self.mutate(self.after,'manifest.json',lambda m:m.update(seconds=12))
        summary=perf.summarize(self.before,self.after)
        self.assertFalse(summary['protocol']['comparable'])
        self.assertIsNone(summary['scenes'][0]['metrics']['frame.interval']['median_p95_change_percent'])

    def test_duration_completion_and_actual_action_counts_checked(self):
        self.mutate(self.after,'synthetic50-1.json',
                    lambda r:r['metrics']['frame.interval'].update(mean_ms=1))
        (self.after/'synthetic50-2.log').write_text('still running\n')
        def remove_actions(report):
            # The completion marker still claims actions=120. Actual counters win.
            report['metrics'].pop('event.import.close')
        self.mutate(self.after,'synthetic50-3.json',remove_actions)
        summary=perf.summarize(self.before,self.after)
        self.assertFalse(summary['protocol']['full'])
        codes={item['code'] for item in summary['after']['issues']}
        self.assertTrue({'short_measurement','completion','missing_actions'} <= codes)

    def test_corrupt_report_and_metadata_are_reported_not_crashed(self):
        (self.after/'synthetic50-1.json').write_text('{')
        self.mutate(self.after,'synthetic50-2.json',lambda r:r.update(metadata=None))
        summary=perf.summarize(self.before,self.after)
        self.assertEqual(len(summary['after']['invalid_runs']),2)
        self.assertFalse(summary['protocol']['comparable'])
        self.assertIn('Incidencia',perf.markdown(summary))

    def test_malformed_manifest_and_missing_lane_still_generate_report(self):
        self.mutate(self.after,'manifest.json',lambda m:m.update(scenes=None))
        summary=perf.summarize(self.before,self.after)
        self.assertFalse(summary['protocol']['full'])
        self.assertTrue(perf.markdown(summary))
        summary=perf.summarize(self.before,self.root/'missing')
        self.assertFalse(summary['protocol']['full'])
        self.assertTrue(perf.markdown(summary))

    def test_large_regression_rejected_and_missing_stage_not_zero(self):
        for repetition in (1,2,3):
            def increase(report):
                frame=report['metrics']['frame.interval']
                for field in ('p50_ms','p95_ms','p99_ms','mean_ms','max_ms'):
                    frame[field]*=1.1
                for sample in frame['samples_time_frame_ms']:
                    sample[2]*=1.1
                report['metrics']['cue.ready_wait_ms']=native_metric(150,count=30,frames=range(30))
            self.mutate(self.after,f'synthetic50-{repetition}.json',increase)
        summary=perf.summarize(self.before,self.after)
        self.assertTrue(summary['protocol']['full'])
        self.assertFalse(summary['protocol']['frame_criterion_passed'])
        self.assertAlmostEqual(summary['scenes'][0]['metrics']['frame.interval']['median_p95_change_percent'],10)
        self.assertIsNone(summary['scenes'][0]['metrics']['cue.ready_wait_ms']['before'])
        self.assertEqual(summary['scenes'][0]['criteria']['after_frame_over_100ms_total'],0)

    def test_changed_gpu_blocks_comparison(self):
        self.mutate(self.after,'synthetic50-1.json',lambda r:r['metadata'].update(renderer='Other GPU'))
        summary=perf.summarize(self.before,self.after)
        self.assertFalse(summary['protocol']['comparable'])
        self.assertFalse(summary['protocol']['full'])


if __name__=='__main__':
    unittest.main()
