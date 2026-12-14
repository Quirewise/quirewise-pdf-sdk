"""Resolve public Quirewise changes. Only small implementation patches can auto-ship."""
import argparse
import datetime
import json
import os
from pathlib import Path
import re
import subprocess

LOCK = Path('native/sources.lock.json')
PATCH_TAG = re.compile(r'native-v0\.2\.(0|[1-9][0-9]*)')
SHA = re.compile('[0-9a-f]{40}')


SDK = "Quirewise/quirewise-pdf-sdk"


def latest_native(releases=None):
    # The SDK also publishes regular vX.Y.Z releases on the same repository.
    if releases is None:
        pages = json.loads(subprocess.check_output([
            "gh", "api", "--paginate", "--slurp", f"repos/{SDK}/releases?per_page=100",
        ]))
        releases = [item for page in pages for item in page]
    stable = [item for item in releases if not item["draft"] and not item["prerelease"]
              and item["tag_name"].startswith("native-v")]
    if not stable:
        raise ValueError("No published native release")
    return max(stable, key=lambda item: item["published_at"])


def next_patch_tag(latest):
    match = PATCH_TAG.fullmatch(latest)
    if not match:
        raise ValueError(f'Native automation requires a stable 0.2.x release, got {latest}')
    return f'native-v0.2.{int(match[1]) + 1}'


def reviewed_audit(file):
    # This exact read-only audit workflow is shared by the pinned repositories.
    # Changes to its content, location or status still require review.
    return (file['filename'] == '.github/workflows/mechanical-audit.yml'
            and file['status'] == 'added'
            and file.get('sha') == '5520a2e4268e1e1e82fdaa62c08ce70be5cfdb14')


def api(path):
    return json.loads(subprocess.check_output(['gh', 'api', 'repos/' + path]))


def only_test_additions(diff):
    # Permit a new test target in BUILD_TESTING, never changes to shipped targets.
    if not diff.startswith('@@') or 'if(BUILD_TESTING)' not in diff.splitlines()[0]:
        return False
    if diff.count('@@') != 2 or any(line.startswith('-') for line in diff.splitlines()):
        return False
    body = ' '.join(line[1:] for line in diff.splitlines() if line.startswith('+')).strip()
    commands = re.findall(r'([a-z_]+)\(([^()]*)\)', body)
    if not commands or re.sub(r'[a-z_]+\([^()]*\)', '', body).strip():
        return False
    return all(cmd in {'add_executable', 'target_compile_features', 'target_link_libraries',
                       'target_compile_definitions', 'add_test'} and '_test' in args
               for cmd, args in commands)


def review_reason(compare):
    files = compare['files']
    if compare['status'] != 'ahead' or len(compare['commits']) != compare['ahead_by']:
        return 'history diverged or comparison incomplete'
    if compare['ahead_by'] > 8 or not 0 < len(files) <= 24 or sum(f['changes'] for f in files) > 1200:
        return 'large change set'
    for f in files:
        path = f['filename']
        if f['status'] not in ('added', 'modified') or not f.get('patch'):
            return 'removed, renamed or opaque file: ' + path
        if reviewed_audit(f):
            continue
        if path == 'CMakeLists.txt' and only_test_additions(f['patch']):
            continue
        if re.fullmatch(r'(?:(?:view|raster|render)/)?(?:src/.*\.[ch]|include/.+/internal/.*\.h|tests/.*\.[ch])', path):
            continue
        if path.endswith('.md'):
            continue
        return 'review public API, build rules or other files: ' + path
    return ''


def resolve(lock, query=api):
    updates, review = [], []
    for item in lock['repos']:
        name, old = item['name'], item['commit']
        if not SHA.fullmatch(old) or not re.fullmatch('quirewise-[a-z0-9-]+', name):
            raise ValueError('Invalid source lock')
        diff = query(f'Quirewise/{name}/compare/{old}...main')
        if diff['status'] == 'identical':
            continue
        reason = review_reason(diff)
        if reason:
            review.append(f'{name} — {reason}')
            continue
        if all(reviewed_audit(f) or f['filename'].endswith('.md')
               or f['filename'].startswith('tests/') for f in diff['files']):
            continue
        new = diff['commits'][-1]['sha']
        if not SHA.fullmatch(new):
            raise ValueError('Malformed upstream SHA')
        item['commit'] = new
        updates.append(f'{name} [{old[:7]} → {new[:7]}](https://github.com/Quirewise/{name}/compare/{old}...{new})')
    return updates, review


def sdk_changes(diff):
    if diff['status'] == 'identical':
        return '', False
    reason = review_reason(diff)
    return reason, not reason and any(re.match(r'(view|render|raster)/(src|include)/', f['filename'])
                                      for f in diff['files'])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--write', action='store_true')
    args = parser.parse_args()
    text = LOCK.read_text(encoding='utf-8')
    lock = json.loads(text)
    before = {r['name']: r['commit'] for r in lock['repos']}
    updates, review = resolve(lock)
    latest = latest_native()['tag_name']
    tag = next_patch_tag(latest)
    head = os.getenv('GITHUB_SHA') or subprocess.check_output(['git', 'rev-parse', 'HEAD'], text=True).strip()
    reason, changed = sdk_changes(api(f'{SDK}/compare/{latest}...{head}'))
    if reason:
        review.append('quirewise-pdf-sdk — ' + reason)
    elif changed:
        updates.append(f'quirewise-pdf-sdk {latest} → {head[:7]}')
    report = [f"Checked {len(before)} pinned repositories against main.", '', '### Eligible patches', *(updates or ['None']), '', '### Manual review', *(review or ['None'])]
    print('\n'.join(report))
    if os.getenv('GITHUB_STEP_SUMMARY'):
        with open(os.environ['GITHUB_STEP_SUMMARY'], 'a', encoding='utf-8') as out:
            print('\n'.join(report), file=out)
    if args.write:
        # Hold the batch when dependencies might need coordinated ABI changes.
        if review:
            raise SystemExit('Manual review required. No refs changed.')
        if before != {r['name']: r['commit'] for r in lock['repos']}:
            for item in lock['repos']:
                text = text.replace(before[item['name']], item['commit'])
            lock['updated'] = datetime.datetime.now(datetime.timezone.utc).date().isoformat()
            text = re.sub(r'"updated": "[0-9-]+"', f'"updated": "{lock["updated"]}"', text)
            if json.loads(text) != lock:
                raise ValueError('Lock serialization mismatch')
            LOCK.write_text(text, encoding='utf-8', newline='\n')
        if updates:
            Path('candidate.md').write_text('\n'.join(report), encoding='utf-8')
        if os.getenv('GITHUB_OUTPUT'):
            with open(os.environ['GITHUB_OUTPUT'], 'a', encoding='utf-8') as out:
                print(f'changed={str(bool(updates)).lower()}\ntag={tag}\nprevious={latest}', file=out)


if __name__ == '__main__':
    main()
