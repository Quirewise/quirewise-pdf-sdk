import os
import tempfile
import unittest
from unittest import mock

import build_native
from upstream import sdk_changes, latest_native, next_patch_tag, resolve, review_reason


class ReleaseSeries(unittest.TestCase):
    def test_only_increments_the_patch(self):
        self.assertEqual(next_patch_tag('native-v0.2.0'), 'native-v0.2.1')
        self.assertEqual(next_patch_tag('native-v0.2.99'), 'native-v0.2.100')

    def test_rejects_other_series_and_nonstable_tags(self):
        for tag in ['native-v0.1.9', 'native-v0.3.0', 'native-v1.2.0',
                    'native-v0.20.0', 'native-v0.2.01', 'native-v0.2.5-rc.1',
                    'native-v0.2.5+build', 'v0.2.5']:
            with self.subTest(tag=tag), self.assertRaises(ValueError):
                next_patch_tag(tag)


class Classification(unittest.TestCase):
    def setUp(self):
        self.diff = dict(status='ahead', ahead_by=1, commits=[dict(sha='b'*40)],
                         files=[dict(filename='src/pdf_object.c', changes=47,
                                     status='modified', patch='+update')])
        self.lock = dict(repos=[dict(name='quirewise-pdf', commit='a'*40)])

    def test_implementation(self):
        updates, review = resolve(self.lock, lambda _: self.diff)
        self.assertFalse(review)
        self.assertEqual(len(updates), 1)
        self.assertEqual(self.lock['repos'][0]['commit'], 'b'*40)

    def test_identical(self):
        self.assertEqual(resolve(self.lock, lambda _: {'status': 'identical'}), ([], []))

    def test_reviewed_audit_never_triggers_a_release_on_its_own(self):
        audit = dict(filename='.github/workflows/mechanical-audit.yml', status='added',
                     sha='5520a2e4268e1e1e82fdaa62c08ce70be5cfdb14', changes=11, patch='+audit')
        only = {**self.diff, 'files': [audit]}
        self.assertEqual(resolve(self.lock, lambda _: only), ([], []))
        self.assertEqual(self.lock['repos'][0]['commit'], 'a'*40)
        self.diff['files'].append(audit)
        self.assertEqual(review_reason(self.diff), '')
        for change in [dict(sha='0'*40), dict(filename='.github/workflows/other.yml'),
                       dict(status='modified'), dict(patch='')]:
            self.assertTrue(review_reason({**only, 'files': [{**audit, **change}]}))

    def test_requires_review(self):
        for name in ['include/quirewise/pdf/pdf.h', 'CMakeLists.txt', '.github/workflows/run.yml']:
            self.diff['files'][0]['filename'] = name
            self.assertTrue(review_reason(self.diff))
        self.diff['files'][0]['filename'] = 'src/file.c'
        for change in [dict(status='behind'), dict(status='diverged'), dict(ahead_by=9), dict(commits=[])]:
            self.assertTrue(review_reason({**self.diff, **change}))

    def test_test_only_cmake(self):
        file = self.diff['files'][0]
        file.update(filename='CMakeLists.txt', patch='@@ -1 +2 @@ if(BUILD_TESTING)\n+ add_executable(pdf_test tests/sample.c)')
        self.assertFalse(review_reason(self.diff))
        file['patch'] += '\n+ add_library(pdf src/file.c)'
        self.assertTrue(review_reason(self.diff))

    def test_sdk_is_compared_to_last_native_tag(self):
        self.assertEqual(sdk_changes({'status': 'identical'}), ('', False))
        for path, expected in [('view/src/open.c', True), ('raster/tests/foo.c', False), ('README.md', False)]:
            self.diff['files'][0]['filename'] = path
            self.assertEqual(sdk_changes(self.diff), ('', expected))
        self.diff['files'][0]['filename'] = 'bindings/dart/lib/quirewise_pdf.dart'
        self.assertTrue(sdk_changes(self.diff)[0])


class NativeChannel(unittest.TestCase):
    def test_shared_release_feed(self):
        def entry(tag, date, draft=False, prerelease=False):
            return dict(tag_name=tag, published_at=date, draft=draft, prerelease=prerelease)
        items = [entry('v0.63.0', '4'), entry('native-v0.2.6', '3', draft=True),
                 entry('native-v0.2.7', '5', prerelease=True), entry('native-v0.2.5', '2'),
                 entry('native-v0.2.4', '1')]
        self.assertEqual(latest_native(items)['tag_name'], 'native-v0.2.5')
        with self.assertRaises(ValueError):
            latest_native(items[:3])
        items.append(entry('native-v0.3.0', '6'))
        with self.assertRaises(ValueError):
            next_patch_tag(latest_native(items)['tag_name'])


class SourceLock(unittest.TestCase):
    def test_matching_checkout_heads(self):
        lock = {'repos': [{'name': 'quirewise-types', 'commit': 'a' * 40},
                          {'name': 'quirewise-core', 'commit': 'b' * 40}]}
        with tempfile.TemporaryDirectory() as root:
            for name in ('quirewise-types', 'quirewise-core'):
                os.makedirs(os.path.join(root, name))
            with mock.patch.object(build_native, '_head_sha',
                                   side_effect=['a' * 40, 'b' * 40]):
                self.assertEqual(build_native.source_mismatches(lock, root), [])

    def test_wrong_or_unreadable_head_is_reported(self):
        lock = {'repos': [{'name': 'quirewise-types', 'commit': 'a' * 40},
                          {'name': 'quirewise-core', 'commit': 'b' * 40}]}
        with tempfile.TemporaryDirectory() as root:
            for name in ('quirewise-types', 'quirewise-core'):
                os.makedirs(os.path.join(root, name))
            with mock.patch.object(build_native, '_head_sha',
                                   side_effect=['f' * 40, None]):
                mismatches = build_native.source_mismatches(lock, root)
        self.assertEqual([item['name'] for item in mismatches],
                         ['quirewise-types', 'quirewise-core'])
        self.assertEqual(mismatches[0]['actual'], 'f' * 40)
        self.assertIsNone(mismatches[1]['actual'])

    def test_missing_checkout_is_left_to_the_missing_sources_check(self):
        lock = {'repos': [{'name': 'quirewise-types', 'commit': 'a' * 40}]}
        with tempfile.TemporaryDirectory() as root:
            with mock.patch.object(build_native, '_head_sha') as head:
                self.assertEqual(build_native.source_mismatches(lock, root), [])
                head.assert_not_called()
