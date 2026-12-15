import 'bindings.dart';
import 'document_source.dart';

/// 单次渲染操作的生命周期状态（与 `QwPdfViewOpState` 数值一致）。
enum RasterOperationState {
  unknown(0),
  queued(1),
  running(2),
  completed(3),
  cancelled(4),
  failed(5);

  const RasterOperationState(this.value);
  final int value;

  static RasterOperationState fromValue(int value) {
    for (final state in values) {
      if (state.value == value) return state;
    }
    return unknown;
  }
}

/// `qwv_operation_cancel` 的结果。
enum RasterCancelResult {
  /// 0：已接受（排队中立即取消；执行中置位并在下一个检查点观察）。
  accepted(0),

  /// 1：此前已请求过取消，重复调用幂等。
  alreadyRequested(1),

  /// 2：调用已结束，取消太晚；已完成的结果不会被追溯取消。
  tooLate(2),

  /// 3：未知或已释放的操作标识。
  unknownOperation(3),

  /// -1：参数错误或当前动态库不支持。
  error(-1);

  const RasterCancelResult(this.value);
  final int value;

  static RasterCancelResult fromValue(int value) {
    for (final result in values) {
      if (result.value == value) return result;
    }
    return error;
  }
}

/// 一次长时间渲染的单次操作标识与协作取消入口。
///
/// 用法：
/// ```dart
/// final operation = RasterOperation.begin();
/// final future = source.rasterize(
///   RasterRequest(page: 0, scale: 2, outWidth: 1200, outHeight: 1600),
///   operation: operation,
/// );
/// // 可在另一个 isolate 中通过 [cancelRasterOperation] 或
/// // `Isolate.run(() => RasterOperation.cancelById(id))` 触发取消。
/// ```
///
/// 规则（与 C/qwv 契约一致）：
/// - 操作单次使用；完成后必须 [release]，最多同时跟踪 64 个操作。
/// - 取消后文档句柄保持可用；调用尚未返回时不得 `close()` 文档。
/// - 执行中接受取消后，实际结果以 `rasterize` 的返回/异常为准：若渲染在观察
///   到取消前已完成，则返回位图且状态为 [RasterOperationState.completed]。
/// - 旧动态库缺少本组符号时 [begin] 抛 `unsupported`，不会静默退化为不可取消。
/// - 原生调用前的预检失败（锁定文档、非法区域/缩放/预算参数、不可用操作状态）
///   发生在提交之前，新操作保持 `queued` 而不是 `failed`；调用方应 `release()`。
///   提交之后的取消/失败才由原生操作表记为 `cancelled`/`failed`。
class RasterOperation {
  RasterOperation._(this.id, this._bindings);

  /// 原生操作标识（进程内唯一，跨 isolate 可用该整数触发取消）。
  final int id;
  final QuirewiseBindings _bindings;

  /// 分配一个排队中的单次操作。旧库抛 `EngineException(unsupported)`。
  static RasterOperation begin({QuirewiseBindings? bindings}) {
    final loaded = bindings ?? QuirewiseBindings.tryLoad();
    if (loaded == null) throw QuirewiseLibraryMissing();
    if (!loaded.supportsCancel) {
      throw EngineException(
        EngineErrorCode.unsupported,
        '当前动态库不支持可取消渲染（缺少 qwv_operation_* 符号）',
      );
    }
    final id = loaded.operationOpen();
    if (id == 0) {
      throw EngineException(EngineErrorCode.limit, '无法分配操作标识（操作表已满或内存不足）');
    }
    return RasterOperation._(id, loaded);
  }

  /// 在任意 isolate 中按操作标识取消。
  static RasterCancelResult cancelById(
    int operationId, {
    QuirewiseBindings? bindings,
  }) {
    final loaded = bindings ?? QuirewiseBindings.tryLoad();
    if (loaded == null) throw QuirewiseLibraryMissing();
    if (!loaded.supportsCancel) {
      throw EngineException(
        EngineErrorCode.unsupported,
        '当前动态库不支持可取消渲染（缺少 qwv_operation_* 符号）',
      );
    }
    return RasterCancelResult.fromValue(loaded.operationCancel(operationId));
  }

  /// 在任意 isolate 中查询操作状态。
  static RasterOperationState stateById(
    int operationId, {
    QuirewiseBindings? bindings,
  }) {
    final loaded = bindings ?? QuirewiseBindings.tryLoad();
    if (loaded == null) throw QuirewiseLibraryMissing();
    if (!loaded.supportsCancel) {
      throw EngineException(
        EngineErrorCode.unsupported,
        '当前动态库不支持可取消渲染（缺少 qwv_operation_* 符号）',
      );
    }
    final value = loaded.operationState(operationId);
    return value == null
        ? RasterOperationState.unknown
        : RasterOperationState.fromValue(value.state);
  }

  /// 在任意 isolate 中释放操作标识（执行中返回 2，不释放）。
  static int releaseById(int operationId, {QuirewiseBindings? bindings}) {
    final loaded = bindings ?? QuirewiseBindings.tryLoad();
    if (loaded == null) throw QuirewiseLibraryMissing();
    if (!loaded.supportsCancel) {
      throw EngineException(
        EngineErrorCode.unsupported,
        '当前动态库不支持可取消渲染（缺少 qwv_operation_* 符号）',
      );
    }
    return loaded.operationRelease(operationId);
  }

  RasterCancelResult cancel() =>
      RasterCancelResult.fromValue(_bindings.operationCancel(id));

  RasterOperationState get state {
    final value = _bindings.operationState(id);
    return value == null
        ? RasterOperationState.unknown
        : RasterOperationState.fromValue(value.state);
  }

  /// 最近一次 `QwStatus`；未结束前为 0，结束后为 OK/错误码。
  int? get status => _bindings.operationState(id)?.status;

  /// 释放操作标识；0 成功、1 未知、2 执行中不可释放。
  int release() => _bindings.operationRelease(id);
}

/// 跨 isolate 的便捷入口：只需操作标识整数。
RasterCancelResult cancelRasterOperation(int operationId) =>
    RasterOperation.cancelById(operationId);

/// 跨 isolate 的便捷入口：查询状态。
RasterOperationState rasterOperationState(int operationId) =>
    RasterOperation.stateById(operationId);

/// 跨 isolate 的便捷入口：释放操作标识。
int releaseRasterOperation(int operationId) =>
    RasterOperation.releaseById(operationId);
