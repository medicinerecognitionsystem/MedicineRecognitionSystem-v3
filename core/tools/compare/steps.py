"""
Follows a few photos through Python's rapidocr and through the core, and compares
what each step makes, so that a difference is found where it starts.

    python tools/compare/steps.py --v2 <v2> [photo names]
"""

import copy
import json
import tempfile

import common

arguments = common.parser(__doc__)
arguments.add_argument("photos", nargs="*")
arguments.add_argument("--stable", action="store_true",
                       help="make NumPy keep the order of equal values, as the core does")
arguments = arguments.parse_args()
tool = arguments.tool.resolve()
v2 = common.use_v2(arguments.v2)

import cv2  # noqa: E402
import numpy as np  # noqa: E402
import rapidocr.main as rapid  # noqa: E402

from utils.ocr_engines import create_engine  # noqa: E402

if arguments.stable:
    argsort = np.argsort
    np.argsort = lambda a, *_, **options: argsort(a, kind="stable")

wrapper = create_engine("rapidocr")
engine = wrapper._engine._engine
seen = {}

# Listen in on each step.
detect = engine._load_det_model()
detect_run = detect.session.__class__.__call__


class Listening:
    def __init__(self, session, name):
        self.session, self.name = session, name

    def __call__(self, values):
        output = self.session(values)
        seen[self.name] = (values.copy(), output.copy())
        return output


detect.session = Listening(detect.session, "det")
post = detect.postprocess_op


def listening_post(prediction, shape):
    boxes, scores = post(prediction, shape)
    seen["box_scores"] = list(scores)
    return boxes, scores


detect.postprocess_op = listening_post
crop = engine.crop_text_regions
turn = engine.cls_and_rotate
read = engine.recognize_txt


def listening_crop(image, boxes):
    seen["resized"], seen["boxes"] = image.copy(), copy.deepcopy(boxes)
    seen["crops"] = [c.copy() for c in crop(image, boxes)]
    return seen["crops"]


def listening_turn(images):
    result = turn(images)
    seen["directions"] = [(int(label == "180"), float(score)) for label, score in result[1].cls_res]
    return result


def listening_read(images):
    result = read(images)
    seen["read"] = list(zip(result.txts, result.scores))
    return result


engine.crop_text_regions, engine.cls_and_rotate, engine.recognize_txt = listening_crop, listening_turn, listening_read


def difference(a, b):
    a, b = np.asarray(a), np.asarray(b)
    if a.shape != b.shape:
        return f"SHAPES {a.shape} {b.shape}"
    if np.array_equal(a, b):
        return "identical"
    gap = np.abs(a.astype(np.float64) - b.astype(np.float64))
    return f"{np.count_nonzero(gap)} of {gap.size} values differ, at most by {gap.max():.3g}"


DEFAULT = ["english_001.jpg", "english_045.jpg", "test_01.jpg", "test_15.jpg"]
for name in arguments.photos or DEFAULT:
    photo = v2 / "dataset/photos" / name
    if not photo.exists():
        print(f"\n{name}: no such photo")
        continue
    image = cv2.imread(str(photo))
    seen.clear()
    detections = wrapper.readtext(image)
    with tempfile.TemporaryDirectory() as folder:
        folder = common.Path(folder)
        common.run_tool(tool, "trace", photo, folder)
        index = json.loads((folder / "index.json").read_text("utf-8"))

        def load(key, dtype=np.uint8):
            return np.fromfile(folder / f"{key}.bin", dtype).reshape(index["shapes"][key])

        print(f"\n{name} {image.shape[1]}x{image.shape[0]}, {len(seen.get('boxes', []))} lines")
        print("  decoded photo ", difference(image, load("image")))
        if "det" in seen:
            values, output = seen["det"]
            print("  model input   ", difference(values.reshape(-1, values.shape[-1], 1), load("det_input", np.float32)))
            print("  model output  ", difference(output[0, 0][..., None], load("det_output", np.float32)))
        if "boxes" in seen:
            print("  sized photo   ", difference(seen["resized"], load("resized")))
            print("  boxes         ", difference(seen["boxes"], index["boxes"]))
            print("  box scores    ", difference(seen["box_scores"], index["box_scores"]))
            results = [difference(c, load(f"crop{i}")) for i, c in enumerate(seen["crops"]) if f"crop{i}" in index["shapes"]]
            other = [r for r in results if r != "identical"]
            print("  crops         ", f"{len(results) - len(other)} of {len(results)} identical", *other[:3])
            print("  directions    ", difference(seen["directions"], index["directions"]))
            texts = [(a[0], b[0]) for a, b in zip(seen["read"], index["read"]) if a[0] != b[0]]
            print("  texts         ", f"{len(texts)} differ", *texts[:5])
            print("  text scores   ", difference([s for _, s in seen["read"]], [s for _, s in index["read"]]))
        mine = index.get("lines") or []
        same = [t for _, t, _ in detections] == [t for _, t, _ in mine]
        print("  final lines   ", "same" if same else f"DIFFERENT: {len(detections)} and {len(mine)}")
        if same and mine:
            print("  final boxes   ", difference([b for b, _, _ in detections], [b for b, _, _ in mine]))
