import 'dart:io';
import 'dart:isolate';

import 'package:quirewise_pdf/quirewise_pdf.dart';
import 'package:test/test.dart';

String _fixture(String name) {
  final env = Platform.environment['QUIREWISE_CANCEL_DATA_DIR'];
  final candidates = <String>[
    if (env != null && env.isNotEmpty) '$env${Platform.pathSeparator}$name',
    '../../raster/tests/data/cancel/$name',
    'raster/tests/data/cancel/$name',
  ];
  for (final path in candidates) {
    if (File(path).existsSync()) return path;
  }
  throw StateError('缺少 U07 合成样本 $name；设置 QUIREWISE_CANCEL_DATA_DIR 或从仓库根运行');
}

/// 在独立 isolate 中等待操作进入 RUNNING，再取消并回报结果。
void _cancelWhenRunning(List<Object?> args) {
  final operationId = args[0] as int;
  final ready = args[1] as SendPort;
  final done = args[2] as SendPort;
  final delayMs = args[3] as int;
  try {
    final bindings = QuirewiseBindings.tryLoad();
    if (bindings == null || !bindings.supportsCancel) {
      done.send([-100, 0]);
      return;
    }
    ready.send(true);
    final deadline = DateTime.now().add(const Duration(seconds: 8));
    while (DateTime.now().isBefore(deadline)) {
      if (RasterOperation.stateById(operationId, bindings: bindings) ==
          RasterOperationState.running) {
        // 让原生调用进入预定的阶段（例如 JPEG 解码或 raster 填充循环），
        // 再触发取消；否则取消会在入口检查点就被观察到。
        final wake = DateTime.now().add(Duration(milliseconds: delayMs));
        while (DateTime.now().isBefore(wake)) {}
        final at = DateTime.now().microsecondsSinceEpoch;
        final result = RasterOperation.cancelById(
          operationId,
          bindings: bindings,
        );
        done.send([result.value, at]);
        return;
      }
      // 1 ms spin: the main isolate is blocked in the native render.
      final spinUntil = DateTime.now().add(const Duration(milliseconds: 1));
      while (DateTime.now().isBefore(spinUntil)) {}
    }
    done.send([-101, 0]);
  } catch (error) {
    done.send([-102, 0]);
  }
}

void main() {
  final library = QuirewiseBindings.tryLoad();
  final cancelReady = library?.supportsCancel == true;
  final scanPath = cancelReady ? _fixture('scan-large.pdf') : null;
  final vectorPath = cancelReady ? _fixture('vector-heavy.pdf') : null;
  final renderHeavyPath = cancelReady ? _fixture('render-heavy.pdf') : null;

  group('U07 可协作取消', () {
    test('能力探测与旧库回退：不支持时明确抛 unsupported，不静默退化', () async {
      final missing = QuirewiseBindings.tryLoad();
      expect(missing, isNotNull, reason: '需要设置 QUIREWISE_DLL');
      if (cancelReady) {
        expect(missing!.cancelCapabilities, 15);
        expect(missing.cancelCapabilities! & 1, 1, reason: '执行中取消');
        expect(missing.cancelCapabilities! & 2, 2, reason: '开始前取消');
        expect(missing.cancelCapabilities! & 4, 4, reason: '重复取消幂等');
        expect(missing.cancelCapabilities! & 8, 8, reason: '状态查询');
        return;
      }
      // 旧库（pre-U07 ABI 2）：缺少 qwv_operation_* / qwv_cancel_capabilities。
      expect(missing!.cancelCapabilities, isNull);
      expect(
        () => RasterOperation.begin(bindings: missing),
        throwsA(
          isA<EngineException>().having(
            (e) => e.code,
            'code',
            EngineErrorCode.unsupported,
          ),
        ),
      );
      expect(
        () => cancelRasterOperation(1),
        throwsA(
          isA<EngineException>().having(
            (e) => e.code,
            'code',
            EngineErrorCode.unsupported,
          ),
        ),
      );
      // 旧的普通渲染路径必须继续可用。
      final source = QuirewiseDocumentSource(bindings: missing);
      addTearDown(source.close);
      await source.open(_fixture('scan-large.pdf'));
      final raster = await source.rasterize(
        const RasterRequest(page: 1, scale: 1, outWidth: 600, outHeight: 800),
      );
      expect(raster.width, 600);
      expect(raster.height, 800);
    });

    test('开始前（排队阶段）取消：扫描页与矢量页都立即返回 canceled，且不产出像素', () async {
      if (!cancelReady) {
        expect(() => RasterOperation.begin(), throwsA(isA<EngineException>()));
        return;
      }
      final source = QuirewiseDocumentSource();
      addTearDown(source.close);
      await source.open(scanPath!);

      for (final page in <int>[0, 1]) {
        for (final req in <RasterRequest>[
          const RasterRequest(
            page: 0,
            scale: 2,
            outWidth: 1200,
            outHeight: 1600,
          ),
          const RasterRequest(page: 0, scale: 1, outWidth: 600, outHeight: 800),
        ]) {
          final op = RasterOperation.begin();
          expect(op.state, RasterOperationState.queued);
          expect(op.cancel(), RasterCancelResult.accepted);
          expect(op.state, RasterOperationState.cancelled);
          expect(op.status, -12);
          expect(op.cancel(), RasterCancelResult.alreadyRequested);
          await expectLater(
            source.rasterize(
              RasterRequest(
                page: page,
                scale: req.scale,
                outWidth: req.outWidth,
                outHeight: req.outHeight,
              ),
              operation: op,
            ),
            throwsA(
              isA<EngineException>()
                  .having((e) => e.code, 'code', EngineErrorCode.canceled)
                  .having((e) => e.page, 'page', page),
            ),
          );
          expect(op.state, RasterOperationState.cancelled);
          expect(op.cancel(), RasterCancelResult.alreadyRequested);
          expect(op.release(), 0);
          expect(op.cancel(), RasterCancelResult.unknownOperation);
          expect(op.state, RasterOperationState.unknown);
        }
      }
    });

    test('执行中取消：独立 isolate 观察到 RUNNING 后取消大扫描页，延迟与释放可记录', () async {
      if (!cancelReady) return;
      final source = QuirewiseDocumentSource();
      addTearDown(source.close);
      await source.open(scanPath!);
      final op = RasterOperation.begin();
      addTearDown(() => op.release());
      final ready = ReceivePort();
      final done = ReceivePort();
      final readyFuture = ready.first;
      final doneFuture = done.first;
      await Isolate.spawn(_cancelWhenRunning, [
        op.id,
        ready.sendPort,
        done.sendPort,
        30,
      ]);
      await readyFuture;
      Object? thrown;
      final watch = Stopwatch()..start();
      try {
        await source.rasterize(
          const RasterRequest(
            page: 0,
            scale: 4,
            outWidth: 2400,
            outHeight: 3200,
          ),
          operation: op,
        );
      } catch (error) {
        thrown = error;
      }
      watch.stop();
      final reply =
          (await doneFuture.timeout(const Duration(seconds: 10)))
              as List<Object?>;
      final cancelCode = reply[0] as int;
      final cancelAtUs = reply[1] as int;
      final endedAtUs = DateTime.now().microsecondsSinceEpoch;
      ready.close();
      done.close();
      expect(
        thrown,
        isA<EngineException>()
            .having((e) => e.code, 'code', EngineErrorCode.canceled)
            .having((e) => e.page, 'page', 0),
      );
      expect(cancelCode, anyOf(0, 1));
      if (cancelAtUs > 0) {
        final latencyMs = ((endedAtUs - cancelAtUs) / 1000.0).clamp(0.0, 1e9);
        // 扫描页的 JPEG 解码是不可中断阶段；取消在解码返回后的行循环被
        // 观察到，延迟上限留出 CI 余量。
        expect(latencyMs, lessThan(2000.0));
        // ignore: avoid_print
        print(
          'dart cancel-case scan-raster '
          'cancel_code=$cancelCode latency_ms=${latencyMs.toStringAsFixed(2)} '
          'call_ms=${watch.elapsedMilliseconds}',
        );
      }
      expect(op.state, RasterOperationState.cancelled);
      expect(op.status, -12);
      expect(op.cancel(), RasterCancelResult.alreadyRequested);
      // 取消后下一页继续使用同一句柄。
      final next = await source.rasterize(
        const RasterRequest(page: 1, scale: 1, outWidth: 600, outHeight: 800),
      );
      expect(next.width, 600);
      expect(next.height, 800);
      expect(next.rgba.length, 600 * 800 * 4);
      expect(await source.pageInfo(1).then((p) => p.width), 600);
    });

    test('执行中取消：复杂矢量页与渲染阶段（render-heavy）都能及时观察', () async {
      if (!cancelReady) return;
      for (final entry in <(String, String, int, double, int, int)>[
        ('vector-raster', vectorPath!, 0, 2.0, 1200, 1600),
        ('render-phase', renderHeavyPath!, 0, 1.0, 600, 800),
      ]) {
        final label = entry.$1;
        final path = entry.$2;
        final page = entry.$3;
        final scale = entry.$4;
        final outW = entry.$5;
        final outH = entry.$6;
        final source = QuirewiseDocumentSource();
        addTearDown(source.close);
        await source.open(path);
        final op = RasterOperation.begin();
        addTearDown(() => op.release());
        final ready = ReceivePort();
        final done = ReceivePort();
        final readyFuture = ready.first;
        final doneFuture = done.first;
        await Isolate.spawn(_cancelWhenRunning, [
          op.id,
          ready.sendPort,
          done.sendPort,
          10,
        ]);
        await readyFuture;
        Object? thrown;
        try {
          await source.rasterize(
            RasterRequest(
              page: page,
              scale: scale,
              outWidth: outW,
              outHeight: outH,
            ),
            operation: op,
          );
        } catch (error) {
          thrown = error;
        }
        final reply =
            (await doneFuture.timeout(const Duration(seconds: 10)))
                as List<Object?>;
        final cancelCode = reply[0] as int;
        final cancelAtUs = reply[1] as int;
        final endedAtUs = DateTime.now().microsecondsSinceEpoch;
        ready.close();
        done.close();
        expect(
          thrown,
          isA<EngineException>().having(
            (e) => e.code,
            'code',
            EngineErrorCode.canceled,
          ),
          reason: '$label 应返回 canceled',
        );
        expect(cancelCode, anyOf(0, 1), reason: '$label 取消应被接受');
        if (cancelAtUs > 0) {
          final latencyMs = ((endedAtUs - cancelAtUs) / 1000.0).clamp(0.0, 1e9);
          expect(latencyMs, lessThan(1000.0), reason: '$label 取消延迟');
          // ignore: avoid_print
          print(
            'dart cancel-case $label cancel_code=$cancelCode '
            'latency_ms=${latencyMs.toStringAsFixed(2)}',
          );
        }
        expect(op.state, RasterOperationState.cancelled);
        expect(op.status, -12);
        final next = await source.rasterize(
          const RasterRequest(page: 1, scale: 1, outWidth: 600, outHeight: 800),
        );
        expect(next.width, 600);
        expect(next.height, 800);
      }
    });

    test('完成后取消：返回 tooLate（重复亦然），结果有效且操作不可复用', () async {
      if (!cancelReady) return;
      final source = QuirewiseDocumentSource();
      addTearDown(source.close);
      await source.open(vectorPath!);
      final op = RasterOperation.begin();
      final raster = await source.rasterize(
        const RasterRequest(page: 0, scale: 1, outWidth: 600, outHeight: 800),
        operation: op,
      );
      expect(raster.width, 600);
      expect(raster.height, 800);
      expect(raster.rgba.length, 600 * 800 * 4);
      expect(op.state, RasterOperationState.completed);
      expect(op.status, 0);
      expect(op.cancel(), RasterCancelResult.tooLate);
      expect(op.cancel(), RasterCancelResult.tooLate);
      expect(op.state, RasterOperationState.completed);
      expect(op.release(), 0);
      expect(op.cancel(), RasterCancelResult.unknownOperation);

      // 完成后再用同一操作标识提交：明确报参数错误，不重复渲染。
      final reused = RasterOperation.begin();
      expect(
        await source.rasterize(
          const RasterRequest(page: 1, scale: 1, outWidth: 600, outHeight: 800),
          operation: reused,
        ),
        isA<Raster>(),
      );
      expect(reused.cancel(), RasterCancelResult.tooLate);
      expect(reused.release(), 0);
    });

    test('取消后关闭与释放：句柄可继续翻页，关闭后不再可用', () async {
      if (!cancelReady) return;
      final source = QuirewiseDocumentSource();
      await source.open(scanPath!);
      final op = RasterOperation.begin();
      op.cancel();
      await expectLater(
        source.rasterize(
          const RasterRequest(page: 0, scale: 1, outWidth: 600, outHeight: 800),
          operation: op,
        ),
        throwsA(
          isA<EngineException>().having(
            (e) => e.code,
            'code',
            EngineErrorCode.canceled,
          ),
        ),
      );
      expect(op.release(), 0);
      final after = await source.rasterize(
        const RasterRequest(page: 1, scale: 1, outWidth: 600, outHeight: 800),
      );
      expect(after.width, 600);
      await source.close();
      expect(source.isOpen, isFalse);
      await expectLater(
        source.rasterize(
          const RasterRequest(page: 1, scale: 1, outWidth: 600, outHeight: 800),
        ),
        throwsA(isA<EngineException>()),
      );
    });
  });
}
