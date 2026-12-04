#!/usr/bin/env python3
"""Summarize every planned run, without pooling or selecting favorable repeats.

  python3 tests/summarize_performance.py --before /tmp/perf-before \
      --after /tmp/perf-after --output /tmp/perf-comparison

Reads native JSON reports and completion markers; never launches Guipper.
Exit 0: complete/comparable protocol and frame p95/p99 regression <=5%.
Exit 1: complete protocol, but that frame criterion failed.
Exit 2: incomplete, invalid, smoke-only, or incomparable protocol. Reports are
still written with explicit coverage; --allow-incomplete permits exit 0 for
monitoring, without changing any validity labels or acceptance results.
"""
import argparse
from collections import Counter
import json
import math
from pathlib import Path
import statistics
import sys

from run_performance import SCENES

FIELDS = ('p50_ms', 'p95_ms', 'p99_ms', 'mean_ms', 'max_ms', 'count', 'retained',
          'over_33ms', 'over_100ms')
EVENTS = ('event.import.open', 'event.import.close', 'event.cue.open', 'event.cue.close')
CORE = ('frame.interval', 'cpu.update', 'cpu.draw', 'cpu.graph')
WINDOW_OFFSETS = (0, 1, 2, 3)


def numeric(value):
    return isinstance(value, (int, float)) and not isinstance(value, bool) and math.isfinite(value)


def spread(values):
    return {'median': statistics.median(values), 'min': min(values), 'max': max(values)} if values else None


def sample_summary(values):
    """Same nearest-rank percentile convention as the native bounded trace."""
    if not values:
        return None
    ordered = sorted(values)
    def q(fraction):
        return ordered[max(0, math.ceil(fraction * len(ordered)) - 1)]
    return {'count': len(values), 'retained': len(values),
            'p50_ms': q(.50), 'p95_ms': q(.95), 'p99_ms': q(.99),
            'mean_ms': statistics.mean(values), 'max_ms': max(values),
            'over_33ms': sum(value > 33 for value in values),
            'over_100ms': sum(value > 100 for value in values)}


def event_windows(metrics):
    """CPU frame intervals only. GPU query results are reported asynchronously.

    Offset 0 is the interval ending at the start of the callback's frame (context
    before the action); offsets 1..3 are following intervals. Do not interpret
    adjacency as proof that the action caused the long frame.
    """
    frame_samples = metrics.get('frame.interval', {}).get('samples_time_frame_ms', [])
    frames = {sample[1]: sample[2] for sample in frame_samples}
    derived, coverage = {}, {}
    all_frames, following_frames = {}, {}
    for event in EVENTS:
        entry = metrics.get(event)
        if not entry:
            continue
        samples = entry.get('samples_time_frame_ms', [])
        unique, following, maxima = {}, {}, []
        offset_values = {offset: [] for offset in WINDOW_OFFSETS}
        complete, without_following = 0, 0
        for sample in samples:
            frame = sample[1]
            available = [(offset, frames[frame + offset]) for offset in WINDOW_OFFSETS if frame + offset in frames]
            complete += len(available) == len(WINDOW_OFFSETS)
            without_following += not any(offset > 0 for offset, _ in available)
            if available:
                maxima.append(max(value for _, value in available))
            for offset, value in available:
                unique[frame + offset] = value
                all_frames[frame + offset] = value
                offset_values[offset].append(value)
                if offset > 0:
                    following[frame + offset] = value
                    following_frames[frame + offset] = value
        for suffix, values in (('frames', list(unique.values())), ('following_frames', list(following.values())),
                               ('max_per_event', maxima)):
            summary = sample_summary(values)
            if summary:
                derived[f'window.{event}.{suffix}'] = summary
        coverage[event] = {
            'recorded_events': entry['count'], 'retained_events': len(samples),
            'complete_windows': complete, 'partial_or_missing_windows': len(samples) - complete,
            'events_without_following_interval': without_following,
            'unique_intervals': len(unique), 'following_unique_intervals': len(following),
            'offsets': {str(offset): sample_summary(values) for offset, values in offset_values.items()},
        }
    for name, values in (('window.all_events.frames', list(all_frames.values())),
                         ('window.all_events.following_frames', list(following_frames.values()))):
        summary = sample_summary(values)
        if summary:
            derived[name] = summary
    return derived, coverage


def issue(lane, code, message, run=None):
    value = {'code': code, 'message': message}
    if run is not None:
        value['run'] = run
    lane['issues'].append(value)


def metric_problem(metric):
    if not isinstance(metric, dict):
        return 'metric is not an object'
    for field in FIELDS:
        if not numeric(metric.get(field)) or metric[field] < 0:
            return f'invalid {field}'
    for field in ('count', 'retained', 'over_33ms', 'over_100ms'):
        if int(metric[field]) != metric[field]:
            return f'nonintegral {field}'
    if not (metric['retained'] <= metric['count'] and metric['over_100ms'] <= metric['over_33ms'] <= metric['count']):
        return 'inconsistent counts'
    if not (metric['p50_ms'] <= metric['p95_ms'] <= metric['p99_ms'] <= metric['max_ms'] + 1e-9):
        return 'inconsistent percentiles'
    samples = metric.get('samples_time_frame_ms')
    if not isinstance(samples, list) or len(samples) != metric['retained']:
        return 'missing or inconsistent retained samples'
    for sample in samples:
        if not isinstance(sample, list) or len(sample) != 3 or any(not numeric(value) or value < 0 for value in sample):
            return 'invalid time/frame/value sample'
        if int(sample[1]) != sample[1]:
            return 'nonintegral sample frame'
    return None


def read_lane(path, name):
    lane = {'name': name, 'directory': str(path.resolve()), 'manifest': {}, 'scenes': [], 'runs': [], 'issues': [],
            'warnings': [], 'missing_runs': [], 'invalid_runs': [], 'unexpected_reports': []}
    manifest_path = path / 'manifest.json'
    try:
        manifest = json.loads(manifest_path.read_text())
        if not isinstance(manifest, dict):
            raise ValueError('not an object')
    except (OSError, ValueError) as error:
        issue(lane, 'manifest', f'Cannot read {manifest_path}: {error}')
        lane['complete'] = lane['full_protocol'] = False
        return lane
    lane['manifest'] = manifest
    scenes = manifest.get('scenes', [])
    if not isinstance(scenes, list) or not scenes or any(not isinstance(scene, str) for scene in scenes) or len(set(scenes)) != len(scenes):
        issue(lane, 'scenes', 'Manifest must contain distinct scene names')
        scenes = []
    lane['scenes'] = scenes
    for field in ('seconds', 'warmup', 'repeat'):
        value = manifest.get(field)
        if not numeric(value) or (value < 0 if field == 'warmup' else value <= 0):
            issue(lane, 'configuration', f'Invalid manifest {field}')
    if manifest.get('actions') not in ('panels', 'idle'):
        issue(lane, 'configuration', 'Actions must be panels or idle')
    repeat = manifest.get('repeat', 0)
    if not numeric(repeat) or int(repeat) != repeat or not 1 <= repeat <= 1000:
        issue(lane, 'configuration', 'Repeat must be an integer from 1 to 1000')
        repeat = 0
    repeat = int(repeat)
    duration = manifest.get('seconds', 0)
    duration = duration if numeric(duration) and duration > 0 else 0
    full_target = (set(scenes) == set(SCENES) and repeat >= 3 and duration >= 300
                   and numeric(manifest.get('warmup')) and manifest['warmup'] >= 30
                   and manifest.get('actions') == 'panels')
    lane['full_protocol_requested'] = full_target
    expected = {f'{Path(scene).stem}-{repetition}': (scene, repetition)
                for scene in scenes for repetition in range(1, repeat + 1)}
    if len(expected) != len(scenes) * repeat:
        issue(lane, 'scene_collision', 'Scene stems collide in report filenames')
    for file in sorted(path.glob('*.json')):
        if file.name == 'manifest.json' or file.name.endswith('-summary.json'):
            continue
        if file.stem not in expected:
            lane['unexpected_reports'].append(file.name)
    if lane['unexpected_reports']:
        issue(lane, 'unexpected_reports', 'Unplanned JSON reports exist; no runs are silently selected from them')
    for stem, (scene, repetition) in expected.items():
        report_path = path / f'{stem}.json'
        if not report_path.is_file():
            lane['missing_runs'].append(stem)
            continue
        try:
            report = json.loads(report_path.read_text())
            if report.get('schema') != 1 or not isinstance(report.get('metrics'), dict):
                raise ValueError('unsupported report schema or missing metrics')
            metrics = report['metrics']
            metadata = report.get('metadata')
            if not isinstance(metadata, dict):
                raise ValueError('missing graphics metadata object')
            if not all(isinstance(metadata.get(key), str) for key in ('renderer', 'gl_version')):
                raise ValueError('invalid renderer/GL version')
            if not all(numeric(metadata.get(key)) for key in ('width', 'height')):
                raise ValueError('invalid render dimensions')
            for metric_name, metric in metrics.items():
                error = metric_problem(metric)
                if error:
                    raise ValueError(f'{metric_name}: {error}')
            for metric_name in CORE:
                if metric_name not in metrics or metrics[metric_name]['count'] == 0:
                    raise ValueError(f'missing measured {metric_name}')
            samples = metrics['frame.interval']['samples_time_frame_ms']
            if not samples:
                raise ValueError('no frame interval samples')
            if any(samples[i][1] >= samples[i+1][1] for i in range(len(samples)-1)):
                raise ValueError('frame interval samples not strictly ordered')
        except (OSError, ValueError, TypeError, AttributeError) as error:
            lane['invalid_runs'].append(stem)
            issue(lane, 'invalid_report', f'{report_path.name}: {error}', stem)
            continue
        frame = metrics['frame.interval']
        measured = frame['count'] * frame['mean_ms'] / 1000
        last_sample_time = frame['samples_time_frame_ms'][-1][0] / 1000
        tolerance = max(.25, duration * .01)
        if duration and (measured < duration - tolerance or last_sample_time < duration - tolerance):
            issue(lane, 'short_measurement', f'Expected {duration:g}s, measured intervals {measured:.3f}s / last sample {last_sample_time:.3f}s', stem)
        if metadata.get('width') != 1920 or metadata.get('height') != 1080:
            issue(lane, 'resolution', 'Run is not 1920×1080', stem)
        if not metadata.get('renderer') or not metadata.get('gl_version'):
            issue(lane, 'graphics_context', 'Run lacks renderer/GL version', stem)
        log_path = path / f'{stem}.log'
        try:
            completed = f'complete scene={scene} actions=' in log_path.read_text(errors='replace')
        except OSError:
            completed = False
        if not completed:
            issue(lane, 'completion', 'Missing native benchmark completion marker', stem)
        if manifest.get('actions') == 'panels':
            minimum = math.floor(duration / 10)
            for event in EVENTS:
                if metrics.get(event, {}).get('count', 0) < minimum:
                    issue(lane, 'missing_actions', f'{event}: fewer than {minimum} expected cycles', stem)
        if name == 'after' and full_target:
            # Fast callbacks do not prove that deferred preparation succeeded.
            # Baseline does not expose this metric; short/single-scene smoke runs
            # are still reported without claiming the complete protocol.
            opened = metrics.get('event.cue.open', {}).get('count', 0)
            ready = metrics.get('cue.ready_wait_ms', {}).get('count')
            if ready is None or ready != opened:
                detail = 'metric absent' if ready is None else f'{ready} ready results'
                issue(lane, 'cue_readiness', f'CUE did not confirm readiness for every opening: {opened} opens, {detail}', stem)
        derived, coverage = event_windows(metrics)
        compact = {key: {field: value[field] for field in FIELDS} for key, value in metrics.items()}
        compact.update(derived)
        truncated = [key for key, value in metrics.items() if value['retained'] < value['count']]
        if truncated:
            lane['warnings'].append(f'{stem}: percentile windows truncated for {", ".join(truncated)}; counts/means/maxima still cover the full run')
        lane['runs'].append({'scene': scene, 'repetition': repetition, 'file': str(report_path.resolve()),
                             'metadata': metadata, 'measured_interval_seconds': measured,
                             'last_frame_sample_seconds': last_sample_time, 'completion_confirmed': completed,
                             'gpu_timing': report.get('gpu_timing', 'not recorded'),
                             'gpu_samples_dropped': report.get('gpu_samples_dropped'),
                             'percentile_window': report.get('percentile_window'),
                             'metrics': compact, 'event_window_coverage': coverage})
    if lane['missing_runs']:
        issue(lane, 'missing_runs', f'{len(lane["missing_runs"])} planned reports have not arrived')
    lane['expected_runs'] = len(expected)
    lane['available_runs'] = len(lane['runs'])
    lane['complete'] = not lane['issues'] and len(lane['runs']) == len(expected) and len(expected) > 0
    lane['full_protocol'] = lane['complete'] and full_target
    if manifest.get('full_protocol') and not lane['full_protocol']:
        lane['warnings'].append('Manifest full_protocol is only a declaration; actual coverage/conditions do not yet satisfy the full protocol')
    return lane


def aggregate(runs, metric_name, expected):
    selected = [(run['repetition'], run['metrics'][metric_name]) for run in runs if metric_name in run['metrics']]
    if not selected:
        return None
    summary = {'runs_with_metric': len(selected), 'expected_runs': expected,
               'repetitions': [repetition for repetition, _ in selected]}
    for field in FIELDS:
        values = [metric[field] for _, metric in selected]
        summary[field] = spread(values)
        if field in ('count', 'retained', 'over_33ms', 'over_100ms'):
            summary[field]['total'] = sum(values)
    return summary


def change(before, after, field):
    if not before or not after:
        return None
    a, b = before[field]['median'], after[field]['median']
    return (b-a)/a*100 if a else (0.0 if b == 0 else None)


def summarize(before_path, after_path):
    before, after = read_lane(before_path, 'before'), read_lane(after_path, 'after')
    mismatches = []
    for key in ('seconds', 'warmup', 'repeat', 'actions'):
        if before['manifest'].get(key) != after['manifest'].get(key):
            mismatches.append(f'Manifest {key} differs')
    if set(before['scenes']) != set(after['scenes']):
        mismatches.append('Scene lists differ')
    contexts = {(run['metadata'].get('renderer'), run['metadata'].get('gl_version'),
                 run['metadata'].get('width'), run['metadata'].get('height'))
                for lane in (before, after) for run in lane['runs']}
    if len(contexts) != 1:
        mismatches.append('Graphics contexts differ or are unavailable')
    if any(lane['invalid_runs'] for lane in (before, after)):
        mismatches.append('One or more planned reports are invalid')
    comparable = not mismatches
    full = before['full_protocol'] and after['full_protocol'] and comparable
    scene_names = list(SCENES)
    scene_names += sorted({run['scene'] for lane in (before, after) for run in lane['runs']} - set(scene_names))
    scenes = []
    for scene in scene_names:
        a = [run for run in before['runs'] if run['scene'] == scene]
        b = [run for run in after['runs'] if run['scene'] == scene]
        names = sorted({name for run in a+b for name in run['metrics']})
        metrics = {}
        for name in names:
            old = aggregate(a, name, before['manifest'].get('repeat', 0))
            new = aggregate(b, name, after['manifest'].get('repeat', 0))
            metrics[name] = {'before': old, 'after': new,
                             'median_p95_change_percent': change(old, new, 'p95_ms') if comparable else None,
                             'median_p99_change_percent': change(old, new, 'p99_ms') if comparable else None}
        frame = metrics.get('frame.interval', {})
        assessed = full and frame.get('before') is not None and frame.get('after') is not None
        criteria = {'assessed': assessed,
                    'frame_p95_within_5_percent': numeric(frame.get('median_p95_change_percent')) and frame['median_p95_change_percent'] <= 5 if assessed else None,
                    'frame_p99_within_5_percent': numeric(frame.get('median_p99_change_percent')) and frame['median_p99_change_percent'] <= 5 if assessed else None,
                    'after_median_p95_within_60fps_budget': frame['after']['p95_ms']['median'] <= 1000/60 if assessed else None,
                    'after_frame_over_100ms_total': frame.get('after', {}).get('over_100ms', {}).get('total') if frame.get('after') else None,
                    'after_following_event_frames_over_100ms_total': metrics.get('window.all_events.following_frames', {}).get('after', {}).get('over_100ms', {}).get('total')
                        if metrics.get('window.all_events.following_frames', {}).get('after') else None}
        scenes.append({'scene': scene, 'before_runs': len(a), 'after_runs': len(b), 'metrics': metrics, 'criteria': criteria})
    accepted = all(scene['criteria']['frame_p95_within_5_percent'] and scene['criteria']['frame_p99_within_5_percent'] for scene in scenes) if full else None
    return {'schema': 1, 'method': 'Median and min/max of each run percentile; never pooled percentiles or selected best repetitions',
            'protocol': {'full': full, 'comparable': comparable, 'mismatches': mismatches,
                         'required_scenes': list(SCENES), 'frame_regression_limit_percent': 5,
                         'frame_criterion_passed': accepted,
                         'status': 'full' if full else 'incomparable' if not comparable else 'incomplete_or_smoke'},
            'limitations': ['Event windows are temporal associations, not proof of causality.',
                           'Event offset 0 is preceding context; offsets 1–3 follow the event. Missing boundary windows are counted explicitly.',
                           'GPU samples are reported when asynchronous queries become available; they are never aligned to callback frames.',
                           'Native percentiles cover retained samples; counts, means and maxima cover the whole measurement.',
                           'Callback, worker time and CUE ready latency are different quantities. A ready wait above 100 ms is not a blocked frame.',
                           'Synthetic scenes and Disregula runs do not validate every production composition, physical device or NDI output.',
                           'Composition/asset hashes and thermal/load telemetry are not present in schema 1; equal content and machine conditions need external verification.'],
            'before': before, 'after': after, 'scenes': scenes}


def fmt_range(metric, field='p95_ms'):
    if not metric:
        return '—'
    value = metric[field]
    return f'{value["median"]:.3f} [{value["min"]:.3f}–{value["max"]:.3f}]'


def total(metric, field):
    return str(metric[field]['total']) if metric else '—'


def window_coverage(lane, scene, event):
    entries = [run['event_window_coverage'][event] for run in lane['runs']
               if run['scene'] == scene and event in run['event_window_coverage']]
    if not entries:
        return '—'
    complete = sum(entry['complete_windows'] for entry in entries)
    retained = sum(entry['retained_events'] for entry in entries)
    recorded = sum(entry['recorded_events'] for entry in entries)
    return f'{complete}/{retained}' + (f' ({recorded} registrados)' if recorded != retained else '')


def markdown(summary):
    """Report template: every scene, both lanes, explicit coverage and limits."""
    protocol = summary['protocol']
    state = {'full': 'COMPLETO', 'incomparable': 'NO COMPARABLE', 'incomplete_or_smoke': 'INCOMPLETO / PRUEBA CORTA'}[protocol['status']]
    out = [f'# Guipper: rendimiento antes/después — {state}', '',
           'Los valores muestran **mediana [mínimo–máximo] entre repeticiones**, en milisegundos. '
           'No se promedian percentiles ni se eligen las mejores ejecuciones.', '', '## Protocolo y cobertura', '']
    for key, label in (('before', 'Antes'), ('after', 'Después')):
        lane = summary[key]; manifest = lane['manifest']
        out += [f'- **{label}:** {lane.get("available_runs",0)}/{lane.get("expected_runs",0)} informes; '
                f'{manifest.get("repeat","?")} repeticiones, {manifest.get("warmup","?")} s de calentamiento + '
                f'{manifest.get("seconds","?")} s medidos; acciones `{manifest.get("actions","?")}`.',
                f'  Binario SHA-256: `{manifest.get("sha256","no registrado")}`.']
        for context, count in Counter((run['metadata'].get('renderer'),run['metadata'].get('gl_version'),run['metadata'].get('width'),run['metadata'].get('height')) for run in lane['runs']).items():
            out.append(f'  {count} informes: {context[0]} · GL {context[1]} · {context[2]}×{context[3]}.')
        if lane['missing_runs']:
            out.append('  Pendientes: '+', '.join(lane['missing_runs'])+'.')
        for item in lane['issues']:
            if item['code'] != 'missing_runs':
                out.append(f'  **Incidencia:** {item.get("run","")} {item["message"]}')
        for warning in lane['warnings']:
            out.append(f'  Observación: {warning}')
    for mismatch in protocol['mismatches']:
        out.append(f'- **Comparación bloqueada:** {mismatch}')
    out += ['', '## Intervalo de cuadros', '',
            '| Escena | Runs A/D | p95 antes | p95 después | Δ p95 | p99 antes | p99 después | Δ p99 | Máximo A/D | >100 ms A/D |',
            '|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|']
    for scene in summary['scenes']:
        metric = scene['metrics'].get('frame.interval', {}); a,b = metric.get('before'),metric.get('after')
        delta=lambda key: '—' if metric.get(key) is None else f'{metric[key]:+.1f}%'
        worst=lambda item:'—' if not item else f'{item["max_ms"]["max"]:.3f}'
        out.append(f'| {Path(scene["scene"]).stem} | {scene["before_runs"]}/{scene["after_runs"]} | '
                   f'{fmt_range(a)} | {fmt_range(b)} | {delta("median_p95_change_percent")} | '
                   f'{fmt_range(a,"p99_ms")} | {fmt_range(b,"p99_ms")} | {delta("median_p99_change_percent")} | '
                   f'{worst(a)} / {worst(b)} | {total(a,"over_100ms")} / {total(b,"over_100ms")} |')
    out += ['', '## Acciones y cuadros cercanos', '',
            'El callback mide el trabajo directo. La ventana incluye el intervalo del cuadro del evento '
            '(contexto previo) y los tres siguientes. Los cuadros se deduplican dentro de cada evento; '
            'la fila global del JSON también elimina solapamientos entre tipos de acción. No se correlacionan muestras GPU.', '',
            '| Escena / acción | Callbacks A/D | Callback p95 antes | Callback p95 después | Ventana p95 antes | Ventana p95 después | Peor ventana A/D | Cuadros siguientes >100 ms A/D | Ventanas completas/retenidas A/D |',
            '|---|---:|---:|---:|---:|---:|---:|---:|---:|']
    for scene in summary['scenes']:
        for event in EVENTS:
            metric=scene['metrics'].get(event,{}); a,b=metric.get('before'),metric.get('after')
            window=scene['metrics'].get(f'window.{event}.frames',{}); wa,wb=window.get('before'),window.get('after')
            following=scene['metrics'].get(f'window.{event}.following_frames',{})
            worst=lambda item:'—' if not item else f'{item["max_ms"]["max"]:.3f}'
            out.append(f'| {Path(scene["scene"]).stem} / {event.removeprefix("event.")} | {total(a,"count")} / {total(b,"count")} | '
                       f'{fmt_range(a)} | {fmt_range(b)} | {fmt_range(wa)} | {fmt_range(wb)} | {worst(wa)} / {worst(wb)} | '
                       f'{total(following.get("before"),"over_100ms")} / {total(following.get("after"),"over_100ms")} | '
                       f'{window_coverage(summary["before"],scene["scene"],event)} / '
                       f'{window_coverage(summary["after"],scene["scene"],event)} |')
    out += ['', '## Tiempo de CPU y GPU', '',
            'Los tiempos GPU se comparan como distribuciones de consultas completas, sin asignarlos al cuadro del callback.', '',
            '| Escena / etapa | p95 antes | p95 después | p99 antes | p99 después | Máximo antes/después |',
            '|---|---:|---:|---:|---:|---:|']
    for scene in summary['scenes']:
        for stage in ('cpu.update','cpu.draw','cpu.graph','gpu.draw','gpu.graph'):
            value=scene['metrics'].get(stage,{})
            a,b=value.get('before'),value.get('after')
            if not a and not b:
                continue
            worst=lambda item:'—' if not item else f'{item["max_ms"]["max"]:.3f}'
            out.append(f'| {Path(scene["scene"]).stem} / {stage} | {fmt_range(a)} | {fmt_range(b)} | '
                       f'{fmt_range(a,"p99_ms")} | {fmt_range(b,"p99_ms")} | {worst(a)} / {worst(b)} |')
    out += ['', '## Preparación y trabajo diferido', '',
            'Una métrica ausente aparece como «—»: no equivale a cero. `cue.ready_wait_ms` mide espera hasta '
            'CUE listo, `cue.prepare_step` trabajo por paso y `import.scan` trabajo del worker.', '',
            '| Escena / etapa | p95 antes | p95 después | Máximo antes/después | Muestras A/D |',
            '|---|---:|---:|---:|---:|']
    stages=('cue.ready_wait_ms','cue.prepare_step','cue.snapshot','cue.clone','cue.first_render',
            'cue.render','cue.retire','cue.storage','import.scan','import.publish','import.preferences',
            'graph.connections','graph.schedule','shader.watch.publish','shader.watch.scan')
    for scene in summary['scenes']:
        for stage in stages:
            value=scene['metrics'].get(stage,{})
            a,b=value.get('before'),value.get('after')
            if not a and not b:
                continue
            worst=lambda item:'—' if not item else f'{item["max_ms"]["max"]:.3f}'
            out.append(f'| {Path(scene["scene"]).stem} / {stage} | {fmt_range(a)} | {fmt_range(b)} | '
                       f'{worst(a)} / {worst(b)} | {total(a,"count")} / {total(b,"count")} |')
    out += ['', '## Criterios y límites', '']
    if not protocol['full']:
        out.append('**No se evalúa aceptación:** faltan ejecuciones, hay diferencias de protocolo o se trata de una prueba corta.')
    else:
        out.append('Criterio de p95/p99 ≤ +5 %: **'+('CUMPLIDO' if protocol['frame_criterion_passed'] else 'NO CUMPLIDO')+' en todas las escenas. Se usa la mediana de las repeticiones; los rangos y máximos siguen visibles.')
        for scene in summary['scenes']:
            criterion=scene['criteria']
            if not criterion['after_median_p95_within_60fps_budget']:
                out.append(f'- {Path(scene["scene"]).stem}: p95 todavía supera 16,67 ms; no se declara estabilidad de 60 FPS.')
            if criterion['after_following_event_frames_over_100ms_total']:
                out.append(f'- {Path(scene["scene"]).stem}: {criterion["after_following_event_frames_over_100ms_total"]} intervalos >100 ms cerca de acciones; revisar los runs, sin atribuir automáticamente la causa.')
    out += ['', 'Cobertura de cada ventana, métricas completas y cada repetición están en `summary.json`. '
            'Los contadores >100 ms son sumas de todas las repeticiones; no son una tasa ni una mediana.', '']
    out += ['- '+value for value in summary['limitations']]
    return '\n'.join(out)+'\n'


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--before',required=True,type=Path)
    parser.add_argument('--after',required=True,type=Path)
    parser.add_argument('--output',type=Path,help='Write summary.json and summary.md here; without it print Markdown')
    parser.add_argument('--allow-incomplete',action='store_true',help='Permit exit 0 for monitoring an incomplete protocol; labels and criteria remain unchanged')
    args=parser.parse_args()
    if args.output and args.output.resolve() in (args.before.resolve(), args.after.resolve()):
        parser.error('Output must differ from the input directories; source reports are read-only')
    summary=summarize(args.before,args.after)
    rendered=markdown(summary)
    if args.output:
        args.output.mkdir(parents=True,exist_ok=True)
        (args.output/'summary.json').write_text(json.dumps(summary,indent=2,ensure_ascii=False)+'\n')
        (args.output/'summary.md').write_text(rendered)
        print(f'{summary["protocol"]["status"]}: {args.output.resolve()}')
    else:
        print(rendered,end='')
    if not summary['protocol']['full']:
        return 0 if args.allow_incomplete else 2
    return 0 if summary['protocol']['frame_criterion_passed'] else 1


if __name__=='__main__':
    sys.exit(main())
