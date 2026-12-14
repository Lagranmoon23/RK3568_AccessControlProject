"""在原 adaface-rknn 环境运行；核对 C++、Python RKNN、FP32 ONNX 特征。"""
import argparse
import json
from pathlib import Path

import cv2
import numpy as np
import onnx
import onnxruntime as ort
from rknnlite.api import RKNNLite


def unit(values):
    result = np.asarray(values, dtype=np.float64).reshape(-1)
    if result.size != 512 or not np.isfinite(result).all() or np.linalg.norm(result) < 1e-12:
        raise ValueError('Invalid feature')
    return result / np.linalg.norm(result)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('report_dir', type=Path)
    args = parser.parse_args()
    folder = Path.home() / 'Desktop/project/step2_character'
    aligned = cv2.imread(str(Path.home() / 'Desktop/aligned_face.png'))
    if aligned is None or aligned.shape != (112, 112, 3):
        raise ValueError('Expected the existing 112x112 aligned image')
    rgb = cv2.cvtColor(aligned, cv2.COLOR_BGR2RGB)
    cpp = unit(np.fromfile(args.report_dir / 'cpp_feature.bin', dtype='<f4'))
    lite = RKNNLite()
    try:
        if lite.load_rknn(str(folder / 'w600k_r50_int8.rknn')) != 0:
            raise RuntimeError('Model load failed')
        if lite.init_runtime() != 0:
            raise RuntimeError('NPU initialization failed')
        outputs = lite.inference(inputs=[rgb[None, ...]], data_format=['nhwc'])
        if outputs is None:
            raise RuntimeError('NPU inference failed')
        python_rknn = unit(outputs[0])
    finally:
        lite.release()
    model = onnx.load(str(folder / 'w600k_r50.onnx'))
    nodes = model.graph.node[:8]
    internal_norm = any(n.name.startswith(('Sub', '_minus')) for n in nodes) and any(
        n.name.startswith(('Mul', '_mul')) for n in nodes)
    tensor = rgb.astype(np.float32)
    if not internal_norm:
        tensor = (tensor - 127.5) / 127.5
    tensor = np.ascontiguousarray(tensor.transpose(2, 0, 1)[None])
    del model
    options = ort.SessionOptions()
    options.intra_op_num_threads = 2
    session = ort.InferenceSession(str(folder / 'w600k_r50.onnx'), options, providers=['CPUExecutionProvider'])
    fp32 = unit(session.run(None, {session.get_inputs()[0].name: tensor})[0])
    report = {
        'cpp_python_rknn_cosine': float(cpp @ python_rknn),
        'cpp_onnx_fp32_cosine': float(cpp @ fp32),
        'cpp_python_rknn_normalized_max_abs_error': float(np.max(np.abs(cpp - python_rknn))),
        'onnx_internal_normalization': internal_norm,
        'scope': 'Single aligned crop; preprocessing parity check, not recognition accuracy.'
    }
    (args.report_dir / 'reference.json').write_text(json.dumps(report, indent=2), encoding='utf-8')
    print(json.dumps(report, indent=2))
    if report['cpp_python_rknn_cosine'] < 0.9999:
        raise RuntimeError('C++/Python RKNN preprocessing mismatch')


if __name__ == '__main__':
    main()
