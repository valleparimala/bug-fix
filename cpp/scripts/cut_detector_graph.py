"""Cut a Paddle-exported detector graph just before NMS (used by export_models.sh).

The exported graph ends in NonMaxSuppression followed by a Squeeze whose rank depends on the number
of detections; OpenVINO's CPU plugin rejects that and NPUs cannot run NMS at all. This keeps
everything up to NMS (outputs: boxes [1,N,4] and scores [1,C,N]); the C++ side does the NMS
(src/vision/MulticlassNms.cpp, parameters 0.7 / 0.01 / 1000 / 300).

Compared with doing this inline in the shell script it
  * reads only the three NMS parameter constants, so an unrelated constant in the graph can never
    abort the export with a numpy reshape error;
  * checks the whole cut graph for tensors whose data does not match their declared shape (the
    "cannot reshape array of size 17 into shape (1,1,1,1)" family) and reports each one with the nodes
    that use it, instead of a bare traceback;
  * prints the versions involved, which is what is needed to compare two machines.

usage: cut_detector_graph.py <stem> <full.onnx> <out.onnx>
"""
import sys

import numpy as np
import onnx
from onnx import numpy_helper

# Element sizes in bytes for the tensor types that can occur in these graphs.
_ITEM_BYTES = {1: 4, 2: 1, 3: 1, 4: 2, 5: 2, 6: 4, 7: 8, 9: 1, 10: 2, 11: 8, 12: 4, 13: 8, 16: 2}


def element_count(t):
    """Number of values actually stored in a TensorProto, whichever field holds them."""
    if t.raw_data:
        return len(t.raw_data) // _ITEM_BYTES.get(t.data_type, 4)
    return max(len(t.float_data), len(t.int32_data), len(t.int64_data), len(t.double_data),
               len(t.uint64_data))


def declared_count(t):
    return int(np.prod(list(t.dims))) if len(t.dims) else 1


def tensors_of(graph):
    """(kind, name, TensorProto) for every Constant value and initializer in the graph."""
    for node in graph.node:
        if node.op_type == "Constant":
            for attr in node.attribute:
                if attr.name == "value":
                    yield "Constant", node.output[0], attr.t
    for init in graph.initializer:
        yield "initializer", init.name, init


def malformed_tensors(graph):
    """Tensors whose stored values do not fill their declared shape."""
    out = []
    for kind, name, t in tensors_of(graph):
        if element_count(t) != declared_count(t):
            out.append((kind, name, list(t.dims), element_count(t)))
    return out


def cut_region_inputs(graph, outputs):
    """Names of every tensor read by a node that the given outputs depend on (the part we keep)."""
    producer = {out: node for node in graph.node for out in node.output}
    needed, stack, seen = set(), list(outputs), set()
    while stack:
        name = stack.pop()
        node = producer.get(name)
        if node is None or id(node) in seen:
            continue
        seen.add(id(node))
        for inp in node.input:
            needed.add(inp)
            stack.append(inp)
    return needed


def consumers(graph, tensor_name):
    return [f"{n.op_type}({n.name or '?'})" for n in graph.node if tensor_name in n.input]


def first_value(t):
    """The first stored value of a tensor, even when its declared shape is wrong."""
    try:
        return float(numpy_helper.to_array(t).reshape(-1)[0])
    except ValueError:
        if t.raw_data:
            dtype = onnx.helper.tensor_dtype_to_np_dtype(t.data_type)
            return float(np.frombuffer(t.raw_data, dtype=dtype)[0])
        for field in (t.float_data, t.int64_data, t.int32_data, t.double_data):
            if len(field):
                return float(field[0])
        raise


def nms_parameters(model, nms):
    """(max_per_class, iou_threshold, score_threshold) from the three constants feeding NMS."""
    constants = {n.output[0]: n for n in model.graph.node if n.op_type == "Constant"}
    values = []
    for name in nms.input[2:5]:
        if name not in constants:
            raise SystemExit(f"NMS parameter '{name}' is not a Constant node; the exporter changed its "
                             f"layout and the C++ NMS parameters must be re-checked")
        values.append(first_value(constants[name].attribute[0].t))
    return values


def main(stem, src, dst):
    print(f"{stem}: onnx {onnx.__version__}, numpy {np.__version__}")
    model = onnx.load(src)

    nms_nodes = [n for n in model.graph.node if n.op_type == "NonMaxSuppression"]
    if not nms_nodes:
        raise SystemExit(f"{stem}: no NonMaxSuppression node in {src}; nothing to cut")
    nms = nms_nodes[0]
    params = nms_parameters(model, nms)
    assert params == [1000.0, 0.7, 0.01] or abs(params[1] - 0.7) < 1e-6, f"NMS parameters changed: {params}"
    print(f"{stem}: NMS max_per_class={params[0]:.0f} iou={params[1]:.2f} score={params[2]:.2f} "
          f"(hard-coded in C++)")

    # Check the whole graph BEFORE cutting: ONNX shape inference (used by extract_model) silently gives
    # up on a malformed tensor and extraction then fails with an unhelpful KeyError.
    kept = cut_region_inputs(model.graph, [nms.input[0], nms.input[1]])
    all_bad = malformed_tensors(model.graph)
    for kind, name, dims, got in all_bad:
        if name not in kept:
            print(f"{stem}: ignoring malformed {kind} '{name}' (shape {dims}, {got} values): it is only used "
                  f"after NMS, which is cut away", file=sys.stderr)
    bad = [b for b in all_bad if b[1] in kept]
    if bad:
        report_and_exit(stem, model.graph, bad)

    onnx.utils.extract_model(src, dst, ["image", "scale_factor"], [nms.input[0], nms.input[1]])
    cut = onnx.load(dst)
    bad = malformed_tensors(cut.graph)
    if bad:
        report_and_exit(stem, cut.graph, bad)

    onnx.checker.check_model(cut)
    print(f"{stem}: wrote {dst} with outputs boxes={nms.input[0]} scores={nms.input[1]} "
          f"({len(cut.graph.node)} nodes, all tensors consistent)")


def report_and_exit(stem, graph, bad):
    print(f"{stem}: {len(bad)} tensor(s) the detector depends on hold a different number of values than "
          f"their shape says:", file=sys.stderr)
    for kind, name, dims, got in bad:
        print(f"  {kind} '{name}': shape {dims} (= {int(np.prod(dims)) if dims else 1} value(s)) "
              f"but {got} stored; used by {', '.join(consumers(graph, name)) or 'nothing'}",
              file=sys.stderr)
    raise SystemExit(
        f"{stem}: the exported model is malformed, so it would not load in OpenVINO / RKNN. Check that "
        f"model.pdmodel and model.pdiparams in cpp/weights/{stem} belong together (compare "
        f"cpp/weights/CHECKSUMS.sha256) and that paddle2onnx / onnx are the versions export_models.sh pins.")


if __name__ == "__main__":
    if len(sys.argv) != 4:
        raise SystemExit(__doc__)
    main(*sys.argv[1:])
