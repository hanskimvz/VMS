#!/usr/bin/env python3
"""Analyzer 서비스: VMS 엔진(vms_engine.exe)과 VLM(Ollama) 사이의 HTTP 서비스.

doc/intelligent-vms-concept.md 7절의 계약을 구현한다. 엔진은 이 서비스만 알고, 모델과 그 위치는 여기서 바꾼다.

    GET  /v1/health        Ollama 에 닿는지, 모델이 있는지
    POST /v1/analyze       프레임 한 장 → 6.1절의 JSON (bbox 는 보낸 이미지의 픽셀 좌표)
    POST /v1/parse_query   자연어 질의 → 검색 조건
    POST /v1/embed, /v1/verify   아직 없다 (501)

파이썬 표준 라이브러리만 쓴다(설치할 것이 없다). 실행:

    ollama pull gemma3:12b                       # 그림을 볼 수 있는 모델이면 된다
    py analyzer/analyzer_service.py --port 8700 --model gemma3:12b
    # 그리고 VMS 의 시스템 설정 > AI 분석 > Analyzer 주소에 http://127.0.0.1:8700

옵션: --host --port --ollama <url> --model <그림 모델> --text-model <질의 해석 모델, 기본은 --model>
      --timeout <초> --keep-alive <예: 30m> --max-queue <n> --num-ctx <n> --verbose

!!! 이 파일은 실제 모델로 한 번도 돌려 보지 못했다 (2026-12-12, 개발 PC 에 Ollama 가 없다). !!!
확인한 것은 tools/fake_ollama.py(정해진 답을 주는 흉내)를 상대로 한 것뿐이다: 요청의 모양, 출력 스키마 강제,
좌표 환산, 어휘 정리, 오류 처리, 엔진과의 왕복. 모델이 실제로 무엇을 답하는지와 프롬프트의 품질은 모른다.

TODO(analyzer): 실제 Ollama + Gemma 로 처음 돌릴 때 확인할 것.
  1. 좌표. 프롬프트는 box_2d 를 [ymin, xmin, ymax, xmax], 0~1000 으로 달라고 한다(Gemma 계열이 익힌 형식).
     썸네일에 그려진 상자가 객체와 맞는지 눈으로 본다. 순서가 [xmin, ymin, ...] 로 나오는 모델이면 box_to_pixels 를 고친다.
  2. 출력 길이와 시간. num_predict(기본 400)에서 JSON 이 잘리면 422 가 난다(로그의 "not valid JSON").
     객체가 많은 장면에서 잘리면 올리되, 한 장에 걸리는 시간이 캡처 간격 x 채널 수를 넘지 않는지 본다
     (doc/intelligent-vms-research.md 4절의 계산).
  3. 어휘. 모델이 enum 밖의 값을 내면 normalize 가 unknown / other 로 바꾼다. --verbose 로 그런 일이 잦은 필드를
     찾아 프롬프트의 설명을 고친다. format 으로 스키마를 강제하므로 드물어야 한다.
  4. parse_query 의 상대 시간("어제 오후", "지난 주말", "3일 전"). PARSE_EXAMPLES 를 늘려 가며 맞춘다.
     작은 모델이 날짜 계산을 틀리면 모델에게는 "yesterday afternoon" 같은 표지만 받고 계산은 여기서 하는 쪽으로 바꾼다.
  5. 동시 처리. 지금은 한 번에 한 요청만 Ollama 로 보낸다(MAX_PARALLEL). OLLAMA_NUM_PARALLEL 을 올려 이득이 있으면 같이 올린다.
  6. 프롬프트를 바꿀 때마다 PROMPT_VERSION 을 올린다. 결과와 함께 DB 에 저장되어 어느 프롬프트의 결과인지 가린다.
  7. /v1/embed (bge-m3 등), /v1/verify: 검색 단계에서 필요해지면 만든다.
  8. 다른 PC 에 둘 때의 인증(토큰 헤더)과 TLS. 지금은 둘 다 없다: 믿을 수 있는 망 안에서만 쓴다.
"""
import argparse
import base64
import datetime
import json
import struct
import sys
import threading
import time
import urllib.error
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

SCHEMA_VERSION = 1
PROMPT_VERSION = "gemma-v1"
MAX_PARALLEL = 1

# --- 어휘 (concept 6.1절). 엔진의 검색 조건과 VMS 화면의 번역 키가 이 글자를 쓴다. ---
TYPES = ["person", "vehicle", "bicycle", "motorcycle", "animal", "bag", "package", "other"]
COLORS = ["black", "white", "gray", "red", "orange", "yellow", "green", "blue", "purple", "pink", "brown", "beige",
          "multicolor", "unknown"]
GENDERS = ["male", "female", "unknown"]
AGE_GROUPS = ["child", "teen", "adult", "senior", "unknown"]
VEHICLE_TYPES = ["sedan", "suv", "van", "truck", "bus", "pickup", "other", "unknown"]
ACTIONS = ["standing", "walking", "running", "sitting", "lying", "carrying", "loitering", "entering", "exiting",
           "parked", "moving", "stopped", "unknown"]
DIRECTIONS = ["left_to_right", "right_to_left", "toward_camera", "away_from_camera", "none"]
REGIONS = ["top_left", "top", "top_right", "left", "center", "right", "bottom_left", "bottom", "bottom_right"]
LIGHTING = ["day", "night", "low_light", "ir"]
CROWD = ["none", "low", "medium", "high"]
WEATHER = ["clear", "rain", "snow", "fog", "unknown"]


def enum(values):
    return {"type": "string", "enum": values}


# 모델에게 받는 모양. 계약(6.1절)보다 납작하다: 출력 토큰이 시간을 좌우하므로 속성을 객체에 바로 두고,
# tags 와 픽셀 좌표는 모델에게 시키지 않고 여기서 만든다.
ANALYZE_SCHEMA = {
    "type": "object",
    "properties": {
        "summary": {"type": "string"},
        "location_type": {"type": "string"},
        "lighting": enum(LIGHTING),
        "weather": enum(WEATHER),
        "crowd_level": enum(CROWD),
        "objects": {
            "type": "array",
            "items": {
                "type": "object",
                "properties": {
                    "type": enum(TYPES),
                    "count": {"type": "integer"},
                    "box_2d": {"type": "array", "items": {"type": "integer"}},
                    "region": enum(REGIONS),
                    "action": enum(ACTIONS),
                    "direction": enum(DIRECTIONS),
                    "gender": enum(GENDERS),
                    "age_group": enum(AGE_GROUPS),
                    "upper_color": enum(COLORS),
                    "upper_type": {"type": "string"},
                    "lower_color": enum(COLORS),
                    "lower_type": {"type": "string"},
                    "accessories": {"type": "array", "items": {"type": "string"}},
                    "vehicle_type": enum(VEHICLE_TYPES),
                    "color": enum(COLORS),
                },
                "required": ["type", "count", "box_2d", "region", "action", "direction"],
            },
        },
        "events": {"type": "array", "items": {"type": "string"}},
        "anomaly": {"type": "boolean"},
        "anomaly_reason": {"type": "string"},
    },
    "required": ["summary", "location_type", "lighting", "weather", "crowd_level", "objects", "events", "anomaly"],
}

ANALYZE_SYSTEM = """You describe one frame from a fixed security camera as JSON for a searchable video archive.

Rules:
- Answer with JSON only, following the schema exactly. Use only the listed enum values; use "unknown" when you cannot tell.
- summary: one English sentence, at most 30 words, about what is visible and what is happening. Mention clothing colors and vehicle colors.
- objects: one entry per person and per vehicle, and per bag, package, bicycle, motorcycle or animal that matters. At most 12 entries. Group identical far-away objects into one entry with count > 1. Ignore furniture and fixed equipment.
- box_2d: [ymin, xmin, ymax, xmax], integers from 0 to 1000, relative to the image height and width. For count > 1, the box around all of them. Use [] if you cannot locate the object.
- People: gender, age_group, upper_color, upper_type (t-shirt, shirt, jacket, coat, hoodie, dress, uniform ...), lower_color, lower_type (pants, shorts, skirt ...), accessories (backpack, bag, hat, helmet, umbrella, mask, glasses ...).
- Vehicles: vehicle_type and color.
- action: what the object is doing. direction: movement relative to the image; "none" if it is not moving.
- location_type: one or two words (parking_lot, entrance, corridor, office, store, street, warehouse, indoor, outdoor ...).
- lighting: "ir" for a black-and-white night-vision picture.
- events: short snake_case labels of notable things (person_passing, vehicle_entering, package_left ...), or [].
- anomaly: true only for something a guard should look at (a fall, a fight, fire, smoke, a break-in); give anomaly_reason then.
- Never identify anyone: no names, no description of faces, no licence plate text, no guesses about ethnicity.
- The time and channel text burned into the picture is not part of the scene. Do not describe it.

Schema:
""" + json.dumps(ANALYZE_SCHEMA, separators=(",", ":"))

PARSE_SCHEMA = {
    "type": "object",
    "properties": {
        "time_from": {"type": "string"},
        "time_to": {"type": "string"},
        "channel_ids": {"type": "array", "items": {"type": "string"}},
        "objects": {
            "type": "array",
            "items": {
                "type": "object",
                "properties": {
                    "type": enum(TYPES),
                    "action": enum(ACTIONS),
                    "direction": enum(DIRECTIONS),
                    "gender": enum(GENDERS),
                    "age_group": enum(AGE_GROUPS),
                    "upper_color": enum(COLORS),
                    "lower_color": enum(COLORS),
                    "color": enum(COLORS),
                    "vehicle_type": enum(VEHICLE_TYPES),
                },
                "required": ["type"],
            },
        },
        "keywords": {"type": "array", "items": {"type": "string"}},
        "free_text": {"type": "string"},
        "confidence": {"type": "number"},
    },
    "required": ["time_from", "time_to", "channel_ids", "objects", "keywords", "free_text", "confidence"],
}

# (질의, now, 답) 예시. 상대 시간을 절대 구간으로 바꾸는 것을 보여 주는 것이 목적이다.
PARSE_EXAMPLES = [
    ("어제 노란색 옷 입고 걸어가는 남자", "2026-09-05T14:00:00+09:00",
     {"time_from": "2026-09-04T00:00:00+09:00", "time_to": "2026-09-05T00:00:00+09:00", "channel_ids": [],
      "objects": [{"type": "person", "gender": "male", "upper_color": "yellow", "action": "walking"}],
      "keywords": [], "free_text": "a man in yellow clothes walking", "confidence": 0.9}),
    ("3시간 전 주차장에 흰색 SUV", "2026-09-05T14:00:00+09:00",
     {"time_from": "2026-09-05T11:00:00+09:00", "time_to": "2026-09-05T14:00:00+09:00", "channel_ids": [],
      "objects": [{"type": "vehicle", "color": "white", "vehicle_type": "suv"}],
      "keywords": ["parking"], "free_text": "a white SUV in the parking lot", "confidence": 0.8}),
    ("a person with a backpack last night", "2026-09-05T09:30:00+09:00",
     {"time_from": "2026-09-04T18:00:00+09:00", "time_to": "2026-09-05T06:00:00+09:00", "channel_ids": [],
      "objects": [{"type": "person"}], "keywords": ["backpack"], "free_text": "a person with a backpack",
      "confidence": 0.8}),
    ("빨간 가방", "2026-09-05T14:00:00+09:00",
     {"time_from": "", "time_to": "", "channel_ids": [], "objects": [{"type": "bag", "color": "red"}],
      "keywords": [], "free_text": "a red bag", "confidence": 0.9}),
]

PARSE_SYSTEM = """You turn a question about recorded security video into search filters, as JSON.

Rules:
- Answer with JSON only, following the schema exactly. Use only the listed enum values. Leave out an object field the question does not mention.
- The question may be in Korean, English or Chinese. All values in your answer are English.
- time_from / time_to: ISO 8601 with the same UTC offset as "now". Work out relative times from "now": "yesterday" is the previous calendar day from 00:00 to the next 00:00, "N days ago" is that calendar day, "N hours ago" is from then until now, "last night" is 18:00 to 06:00, "morning" 06:00-12:00, "afternoon" 12:00-18:00, "evening" 18:00-24:00. If the question gives no time, use "" for both.
- channel_ids: ids of the cameras the question names (match the names given in "cameras"), otherwise [].
- objects: one entry per kind of thing the question asks for. For a person, "노란 옷" or "yellow clothes" without saying top or bottom is upper_color. For a vehicle or a bag use color.
- keywords: at most 4 single English words for things that have no field (backpack, umbrella, helmet, ladder ...). Never repeat a color, an object type or an action there.
- free_text: the whole question in plain English, without the time.
- confidence: 0 to 1, how sure you are that you understood the question.

Schema:
""" + json.dumps(PARSE_SCHEMA, separators=(",", ":")) + "\n\nExamples:\n" + "\n".join(
    "now: %s\nquestion: %s\nanswer: %s" % (now, question, json.dumps(answer, ensure_ascii=False, separators=(",", ":")))
    for question, now, answer in PARSE_EXAMPLES)


class ServiceError(Exception):
    """HTTP 상태와 함께 클라이언트에 돌려줄 오류."""

    def __init__(self, status, message):
        super().__init__(message)
        self.status = status
        self.message = message


def log(text):
    sys.stderr.write("analyzer: %s\n" % text)
    sys.stderr.flush()


def jpeg_size(data):
    """JPEG 의 (폭, 높이). 읽지 못하면 None."""
    if data[:2] != b"\xff\xd8":
        return None
    pos = 2
    while pos + 9 < len(data):
        if data[pos] != 0xFF:
            pos += 1
            continue
        marker = data[pos + 1]
        if marker in (0xC0, 0xC1, 0xC2):
            height, width = struct.unpack(">HH", data[pos + 5:pos + 9])
            return width, height
        if marker == 0xFF or 0xD0 <= marker <= 0xD9:
            pos += 2
            continue
        pos += 2 + struct.unpack(">H", data[pos + 2:pos + 4])[0]
    return None


def pick(value, allowed, fallback):
    """value 가 어휘에 있으면 그것, 없으면 fallback."""
    text = str(value).strip().lower().replace(" ", "_").replace("-", "_") if isinstance(value, str) else ""
    if text in allowed:
        return text
    # "light_blue", "dark_gray" 처럼 꾸밈말이 붙은 값은 마지막 낱말이 어휘에 있으면 그것으로 본다.
    last = text.rsplit("_", 1)[-1]
    if last == "grey":
        last = "gray"
    return last if last in allowed else fallback


def clean_word(value, limit=40):
    """자유 낱말(upper_type, location_type, 이벤트 이름): 소문자, 짧게. 쓸 수 없으면 ""."""
    if not isinstance(value, str):
        return ""
    text = value.strip().lower()[:limit]
    return "" if text in ("", "unknown", "none", "n/a") else text


def box_to_pixels(box, width, height):
    """모델의 [ymin, xmin, ymax, xmax] (0~1000) → 이미지 픽셀의 {x, y, w, h}. 쓸 수 없으면 None."""
    if not isinstance(box, list) or len(box) != 4 or not all(isinstance(v, (int, float)) for v in box):
        return None
    ymin, xmin, ymax, xmax = [max(0.0, min(1000.0, float(v))) for v in box]
    if ymax <= ymin or xmax <= xmin:
        return None
    x = int(xmin * width / 1000.0)
    y = int(ymin * height / 1000.0)
    w = min(width - x, int(round((xmax - xmin) * width / 1000.0)))
    h = min(height - y, int(round((ymax - ymin) * height / 1000.0)))
    if w <= 0 or h <= 0:
        return None
    return {"x": x, "y": y, "w": w, "h": h}


def normalize_analysis(raw, request, width, height, model, latency_ms):
    """모델의 답(ANALYZE_SCHEMA)을 계약(6.1절)의 문서로 바꾼다. 어휘 밖의 값은 unknown 으로, 좌표는 픽셀로."""
    if not isinstance(raw, dict):
        raise ServiceError(422, "the model's answer is not a JSON object")
    summary = raw.get("summary")
    if not isinstance(summary, str) or not summary.strip():
        raise ServiceError(422, "the model's answer has no summary")

    objects = []
    tags = []

    def tag(word):
        if word and word not in ("unknown", "none", "other") and word not in tags:
            tags.append(word)

    for item in (raw.get("objects") or [])[:12]:
        if not isinstance(item, dict):
            continue
        kind = pick(item.get("type"), TYPES, "other")
        attributes = {}
        if kind == "person":
            attributes["gender"] = pick(item.get("gender"), GENDERS, "unknown")
            attributes["age_group"] = pick(item.get("age_group"), AGE_GROUPS, "unknown")
            attributes["upper_color"] = pick(item.get("upper_color"), COLORS, "unknown")
            attributes["lower_color"] = pick(item.get("lower_color"), COLORS, "unknown")
            for key in ("upper_type", "lower_type"):
                word = clean_word(item.get(key))
                if word:
                    attributes[key] = word
            accessories = [clean_word(a) for a in item.get("accessories") or [] if clean_word(a)][:6]
            if accessories:
                attributes["accessories"] = accessories
        elif kind == "vehicle":
            attributes["vehicle_type"] = pick(item.get("vehicle_type"), VEHICLE_TYPES, "unknown")
            attributes["color"] = pick(item.get("color"), COLORS, "unknown")
        else:
            color = pick(item.get("color"), COLORS, "unknown")
            if color != "unknown":
                attributes["color"] = color
        count = item.get("count")
        entry = {
            "type": kind,
            "count": count if isinstance(count, int) and 1 <= count <= 999 else 1,
            "attributes": attributes,
            "action": pick(item.get("action"), ACTIONS, "unknown"),
            "direction": pick(item.get("direction"), DIRECTIONS, "none"),
            # bbox 가 있으면 엔진이 그 중심으로 region 을 다시 계산한다. 없을 때만 이 값이 쓰인다.
            "region": pick(item.get("region"), REGIONS, "center"),
            "bbox": box_to_pixels(item.get("box_2d"), width, height),
        }
        objects.append(entry)
        tag(kind)
        for key in ("gender", "upper_color", "lower_color", "color", "vehicle_type"):
            tag(attributes.get(key, ""))
        for word in attributes.get("accessories", []):
            tag(word)
        tag(entry["action"])

    events = [e for e in (clean_word(v) for v in raw.get("events") or []) if e][:8]
    anomaly = raw.get("anomaly") is True
    return {
        "schema_version": SCHEMA_VERSION,
        "channel_id": request.get("channel_id"),
        "captured_at": request.get("ts"),
        "frame": {"width": width, "height": height},
        "scene": {
            "summary": summary.strip()[:400],
            "location_type": clean_word(raw.get("location_type")).replace(" ", "_") or "unknown",
            "lighting": pick(raw.get("lighting"), LIGHTING, "day"),
            "weather": pick(raw.get("weather"), WEATHER, "unknown"),
            "crowd_level": pick(raw.get("crowd_level"), CROWD, "none" if not objects else "low"),
        },
        "objects": objects,
        "events": events,
        "tags": tags,
        "anomaly": {"flag": anomaly, "reason": str(raw.get("anomaly_reason") or "")[:200] if anomaly else ""},
        "model": {"name": model, "prompt_version": PROMPT_VERSION, "latency_ms": latency_ms},
    }


def read_time(text, now):
    """모델이 준 시각을 시간대가 붙은 ISO 8601 로. 시간대가 없으면 now 의 것을 붙인다. 쓸 수 없으면 None."""
    if not isinstance(text, str) or not text.strip():
        return None
    try:
        value = datetime.datetime.fromisoformat(text.strip().replace("Z", "+00:00"))
    except ValueError:
        return None
    if value.tzinfo is None:
        value = value.replace(tzinfo=now.tzinfo)
    return value


def normalize_query(raw, request, now):
    """모델의 답(PARSE_SCHEMA)을 계약의 parse_query 응답으로 바꾼다."""
    if not isinstance(raw, dict):
        raise ServiceError(422, "the model's answer is not a JSON object")
    answer = {}
    time_from = read_time(raw.get("time_from"), now)
    time_to = read_time(raw.get("time_to"), now)
    if time_from and not time_to:
        time_to = now
    if time_from and time_to and time_to > time_from:
        answer["time"] = {"from": time_from.isoformat(), "to": time_to.isoformat()}

    known = {str(channel.get("id")) for channel in request.get("channels") or [] if isinstance(channel, dict)}
    answer["channel_ids"] = [c for c in raw.get("channel_ids") or [] if isinstance(c, str) and c in known]

    objects = []
    for item in (raw.get("objects") or [])[:8]:
        if not isinstance(item, dict):
            continue
        entry = {}
        kind = pick(item.get("type"), TYPES, "")
        if kind:
            entry["type"] = kind
        action = pick(item.get("action"), ACTIONS, "unknown")
        if action != "unknown":
            entry["action"] = action
        direction = pick(item.get("direction"), DIRECTIONS, "none")
        if direction != "none":
            entry["direction"] = direction
        attributes = {}
        for key, allowed in (("gender", GENDERS), ("age_group", AGE_GROUPS), ("upper_color", COLORS),
                             ("lower_color", COLORS), ("color", COLORS), ("vehicle_type", VEHICLE_TYPES)):
            word = pick(item.get(key), allowed, "unknown")
            if word != "unknown":
                attributes[key] = word
        if attributes:
            entry["attributes"] = attributes
        if entry:
            objects.append(entry)
    answer["objects"] = objects
    answer["keywords"] = [k for k in (clean_word(v) for v in raw.get("keywords") or []) if k][:4]
    answer["free_text"] = str(raw.get("free_text") or request.get("query") or "")[:500]
    confidence = raw.get("confidence")
    answer["confidence"] = max(0.0, min(1.0, float(confidence))) if isinstance(confidence, (int, float)) else 0.5
    return answer


class Ollama:
    """Ollama 의 /api/chat 을 부른다. 한 번에 MAX_PARALLEL 개만 보내고, 기다리는 요청이 너무 많으면 거절한다."""

    def __init__(self, options):
        self.options = options
        self.slots = threading.Semaphore(MAX_PARALLEL)
        self.lock = threading.Lock()
        self.waiting = 0
        self.done = 0
        self.failed = 0

    def chat(self, model, system, user, schema, images=None, num_predict=400):
        with self.lock:
            if self.waiting >= self.options.max_queue:
                raise ServiceError(503, "busy: %d requests are already waiting for the model" % self.waiting)
            self.waiting += 1
        try:
            with self.slots:
                return self._chat(model, system, user, schema, images, num_predict)
        finally:
            with self.lock:
                self.waiting -= 1

    def _chat(self, model, system, user, schema, images, num_predict):
        message = {"role": "user", "content": user}
        if images:
            message["images"] = images
        body = {
            "model": model,
            "messages": [{"role": "system", "content": system}, message],
            "format": schema,            # 출력을 이 JSON 스키마로 강제한다 (Ollama structured outputs)
            "stream": False,
            "keep_alive": self.options.keep_alive,
            "options": {"temperature": 0, "num_ctx": self.options.num_ctx, "num_predict": num_predict},
        }
        request = urllib.request.Request(self.options.ollama + "/api/chat", data=json.dumps(body).encode("utf-8"),
                                         headers={"Content-Type": "application/json"})
        try:
            with urllib.request.urlopen(request, timeout=self.options.timeout) as response:
                reply = json.loads(response.read())
        except urllib.error.HTTPError as error:
            self.failed += 1
            detail = error.read().decode("utf-8", "replace")[:300]
            # 모델이 없다(404) 같은 설정 문제도 엔진이 그 캡처를 버리지 않도록 503 으로 알린다.
            raise ServiceError(503, "Ollama answered HTTP %d: %s" % (error.code, detail))
        except (urllib.error.URLError, OSError, ValueError) as error:
            self.failed += 1
            raise ServiceError(503, "cannot reach Ollama at %s: %s" % (self.options.ollama, error))
        content = (reply.get("message") or {}).get("content", "")
        try:
            parsed = json.loads(content)
        except ValueError:
            self.failed += 1
            if self.options.verbose:
                log("not valid JSON from the model: %r" % content[:500])
            raise ServiceError(422, "the model's answer is not valid JSON (cut off at num_predict?)")
        self.done += 1
        return parsed

    def tags(self):
        with urllib.request.urlopen(self.options.ollama + "/api/tags", timeout=3) as response:
            return [m.get("name") for m in json.loads(response.read()).get("models", [])]


class Handler(BaseHTTPRequestHandler):
    options = None
    ollama = None
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):
        if self.options.verbose:
            log(fmt % args)

    def reply(self, status, body):
        data = json.dumps(body, ensure_ascii=False).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        if self.path != "/v1/health":
            self.reply(404, {"error": "not found"})
            return
        models = {"vlm": self.options.model, "llm": self.options.text_model, "embed": None}
        try:
            installed = self.ollama.tags()
        except (urllib.error.URLError, OSError, ValueError) as error:
            self.reply(200, {"status": "ollama_unreachable", "error": str(error), "models": models, "gpu": None,
                             "queue_depth": self.ollama.waiting})
            return
        missing = [m for m in {self.options.model, self.options.text_model}
                   if m not in installed and m + ":latest" not in installed]
        self.reply(200, {"status": "model_missing" if missing else "ok", "missing": missing, "models": models,
                         "installed": installed, "gpu": None, "queue_depth": self.ollama.waiting,
                         "done": self.ollama.done, "failed": self.ollama.failed, "prompt_version": PROMPT_VERSION})

    def do_POST(self):
        try:
            length = int(self.headers.get("Content-Length", "0"))
            try:
                request = json.loads(self.rfile.read(length))
            except ValueError:
                raise ServiceError(400, "the request body is not JSON")
            if not isinstance(request, dict):
                raise ServiceError(400, "the request body must be a JSON object")
            if self.path == "/v1/analyze":
                self.reply(200, self.analyze(request))
            elif self.path == "/v1/parse_query":
                self.reply(200, self.parse_query(request))
            elif self.path in ("/v1/embed", "/v1/verify"):
                raise ServiceError(501, "not implemented yet")
            else:
                raise ServiceError(404, "not found")
        except ServiceError as error:
            if error.status >= 500 or self.options.verbose:
                log("%s -> %d %s" % (self.path, error.status, error.message))
            self.reply(error.status, {"error": error.message})

    def analyze(self, request):
        try:
            image = base64.b64decode(request.get("image_b64") or "", validate=True)
        except ValueError:
            raise ServiceError(400, "image_b64 is not base64")
        size = jpeg_size(image)
        if not size:
            raise ServiceError(400, "image_b64 is not a JPEG")
        width, height = size
        hints = request.get("hints") if isinstance(request.get("hints"), dict) else {}
        user = "Describe this frame."
        if hints.get("channel_name"):
            user += " The camera is named \"%s\"." % str(hints["channel_name"])[:60]
        if hints.get("location_type"):
            user += " It shows: %s." % str(hints["location_type"])[:60]
        started = time.time()
        raw = self.ollama.chat(self.options.model, ANALYZE_SYSTEM, user, ANALYZE_SCHEMA,
                               images=[base64.b64encode(image).decode("ascii")], num_predict=self.options.num_predict)
        latency_ms = int((time.time() - started) * 1000)
        result = normalize_analysis(raw, request, width, height, self.options.model, latency_ms)
        if self.options.verbose:
            log("analyze %s: %d object(s), %d ms: %s" % (request.get("channel_id"), len(result["objects"]), latency_ms,
                                                         result["scene"]["summary"][:80]))
        return result

    def parse_query(self, request):
        query = request.get("query")
        if not isinstance(query, str) or not query.strip():
            raise ServiceError(400, "query is required")
        try:
            now = datetime.datetime.fromisoformat(str(request.get("now", "")).replace("Z", "+00:00"))
        except ValueError:
            now = datetime.datetime.now().astimezone()
        if now.tzinfo is None:
            now = now.astimezone()
        cameras = [{"id": str(c.get("id")), "name": str(c.get("name", ""))}
                   for c in request.get("channels") or [] if isinstance(c, dict)][:64]
        user = "now: %s (%s, %s)\ncameras: %s\nquestion: %s\nanswer:" % (
            now.isoformat(timespec="seconds"), now.strftime("%A"), request.get("tz") or "local time",
            json.dumps(cameras, ensure_ascii=False, separators=(",", ":")), query.strip()[:500])
        raw = self.ollama.chat(self.options.text_model, PARSE_SYSTEM, user, PARSE_SCHEMA, num_predict=300)
        answer = normalize_query(raw, request, now)
        if self.options.verbose:
            log("parse_query %r -> %s" % (query, json.dumps(answer, ensure_ascii=False)))
        return answer


def main():
    parser = argparse.ArgumentParser(description="Analyzer service for the VMS engine (Ollama + a vision model).")
    parser.add_argument("--host", default="127.0.0.1", help="address to listen on (0.0.0.0 for other PCs: there is no login)")
    parser.add_argument("--port", type=int, default=8700)
    parser.add_argument("--ollama", default="http://127.0.0.1:11434", help="address of the Ollama server")
    parser.add_argument("--model", default="gemma3:12b", help="vision model used for /v1/analyze")
    parser.add_argument("--text-model", default="", help="model used for /v1/parse_query (default: the vision model)")
    parser.add_argument("--timeout", type=int, default=120, help="seconds to wait for one answer from Ollama")
    parser.add_argument("--keep-alive", default="30m", help="how long Ollama keeps the model loaded")
    parser.add_argument("--num-ctx", type=int, default=4096)
    parser.add_argument("--num-predict", type=int, default=400, help="output token limit for one frame")
    parser.add_argument("--max-queue", type=int, default=8, help="requests allowed to wait for the model; more get 503")
    parser.add_argument("--verbose", action="store_true")
    parser.add_argument("--duration", type=int, default=0, help="exit after N seconds (testing)")
    options = parser.parse_args()
    # 로그에 한국어 질의가 들어간다. 콘솔의 글자표에 없는 글자 때문에 죽지 않게 한다.
    sys.stderr.reconfigure(errors="backslashreplace")
    options.ollama = options.ollama.rstrip("/")
    options.text_model = options.text_model or options.model
    Handler.options = options
    Handler.ollama = Ollama(options)

    server = ThreadingHTTPServer((options.host, options.port), Handler)
    server.daemon_threads = True
    log("listening on http://%s:%d, Ollama at %s, model %s (questions: %s), prompt %s"
        % (options.host, options.port, options.ollama, options.model, options.text_model, PROMPT_VERSION))
    if options.duration > 0:
        threading.Timer(options.duration, server.shutdown).start()
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
