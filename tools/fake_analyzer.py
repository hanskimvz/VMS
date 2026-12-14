#!/usr/bin/env python3
"""가짜 Analyzer: 엔진(vms_engine.exe)의 분석 흐름을 VLM 없이 시험하기 위한 서버.

doc/intelligent-vms-concept.md 7절의 계약 가운데 엔진이 지금 쓰는 것만 흉내 낸다.

    GET  /v1/health    {"status": "ok", ...}
    POST /v1/analyze   6.1절 형식의 JSON (내용은 그림과 상관없이 지어낸 것이다)
    POST /v1/parse_query   자연어 질의 → 검색 조건. LLM 이 아니라 아래 단어표로 찾는 흉내다:
                           표에 있는 한국어·영어 낱말(어제, 3일 전, 노란, 남자, 차, 걷는 ...)만 알아듣는다.

그림은 보지 않는다. JPEG 머리에서 크기만 읽어 frame 에 넣고, 요청마다 돌아가며 몇 가지 장면을 답한다.
파이썬 표준 라이브러리만 쓴다.

    py tools/fake_analyzer.py --port 8700
    vms_engine.exe ...        # 그리고 PUT /settings {"analysis": {"analyzerUrl": "http://127.0.0.1:8700"}}

시험용 옵션:
    --delay <ms>      답하기 전에 기다린다 (추론 시간 흉내)
    --mode ok         정상 (기본)
    --mode bad-frame  frame 크기를 틀리게 답한다 → 엔진이 검사에서 거절해야 한다
    --mode bad-json   JSON 이 아닌 글을 답한다
    --mode http400    400 으로 답한다 → 그 캡처만 실패
    --mode http503    503 으로 답한다 → 엔진이 캡처를 그대로 두고 나중에 다시 시도해야 한다

실제 Analyzer 의 코드는 analyzer/analyzer_service.py 에 있다(Ollama 를 부른다. 실제 모델로는 아직 돌려 보지 못했다).
이 파일은 Ollama 없이 엔진 쪽만 시험할 때 쓴다. 아래는 그 서비스를 만들 때의 메모다:
  - /v1/analyze: image_b64 를 Ollama /api/chat 에 넘기고, format 에 6.1절의 JSON 스키마를 주어 출력을 강제한다.
    모델이 내는 정규화 좌표(Gemma 계열은 0~1000)를 요청 이미지의 픽셀 좌표로 바꿔 bbox 에 넣는다.
    frame 은 받은 이미지의 실제 크기여야 한다(엔진이 검사한다).
  - 프롬프트: 영어, enum 어휘 고정, 신원을 특정하는 속성(얼굴, 번호판 글자) 금지 (6.4절, research 8절).
    prompt_version 을 바꿀 때마다 model.prompt_version 에 그 값을 넣는다.
  - /v1/parse_query: 텍스트 LLM 에 질의, now, tz, 채널 이름 목록을 주고 7절의 JSON 을 스키마로 강제한다.
    time 은 시간대가 붙은 ISO 8601, 값은 6.1절의 enum 어휘만. 모르는 것은 채우지 말고 빼거나 "unknown".
    한국어·중국어 질의를 영어 enum 으로 옮기는 것이 이 단계의 일이다. 엔진의 QueryParser 가 답을 다시 걸러 쓴다.
  - /v1/embed, /v1/verify: 검색 단계에서 필요하다. 엔진은 아직 부르지 않는다.
  - 바쁠 때는 429 나 503 으로 답한다. 엔진은 그 캡처를 버리지 않고 간격을 늘려 가며 다시 보낸다.
"""
import argparse
import base64
import datetime
import json
import re
import struct
import sys
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

SCENES = [
    {
        "summary": "A man in a yellow t-shirt and black pants walks left to right across the room.",
        "objects": [{
            "type": "person", "count": 1,
            "attributes": {"gender": "male", "age_group": "adult", "upper_color": "yellow", "upper_type": "t-shirt",
                           "lower_color": "black", "lower_type": "pants", "accessories": ["backpack"]},
            "action": "walking", "direction": "left_to_right", "region": "bottom_right",   # 일부러 틀린 값: 엔진이 고쳐야 한다
            "box": (0.40, 0.30, 0.12, 0.45),
        }],
        "events": ["person_passing"],
        "tags": ["person", "male", "yellow", "walking", "backpack"],
    },
    {
        "summary": "A white sedan is parked in the top-left; nobody is visible.",
        "objects": [{
            "type": "vehicle", "count": 1,
            "attributes": {"vehicle_type": "sedan", "color": "white"},
            "action": "parked", "direction": "none", "region": "top_left",
            "box": (0.04, 0.08, 0.25, 0.20),
        }],
        "events": [],
        "tags": ["vehicle", "white", "sedan", "parked"],
    },
    {
        "summary": "An empty room with an air conditioner on the wall; nothing is moving.",
        "objects": [],
        "events": [],
        "tags": ["empty"],
    },
    {
        "summary": "Two people stand near the door, one carrying a red bag.",
        "objects": [
            {"type": "person", "count": 2,
             "attributes": {"gender": "unknown", "age_group": "adult", "upper_color": "blue", "lower_color": "gray"},
             "action": "standing", "direction": "none", "region": "right", "box": None},   # 위치를 못 잡은 경우
            {"type": "bag", "count": 1, "attributes": {"color": "red"},
             "action": "unknown", "direction": "none", "region": "right",
             "box": (0.70, 0.55, 0.08, 0.10)},
        ],
        "events": [],
        "tags": ["person", "standing", "bag", "red"],
    },
]


# --- /v1/parse_query 흉내: 낱말 → enum. 실제 Analyzer 는 LLM 이 한다. ---
COLOR_WORDS = {
    "yellow": ["노란", "노랑", "yellow"], "red": ["빨간", "빨강", "붉은", "red"], "blue": ["파란", "파랑", "blue"],
    "white": ["흰", "하얀", "white"], "black": ["검은", "검정", "까만", "black"], "gray": ["회색", "gray", "grey"],
    "green": ["초록", "녹색", "green"], "orange": ["주황", "orange"], "brown": ["갈색", "brown"],
    "pink": ["분홍", "핑크", "pink"], "purple": ["보라", "purple"],
}
TYPE_WORDS = {
    "person": ["사람", "남자", "여자", "남성", "여성", "person", "people", "man", "woman"],
    "vehicle": ["차량", "자동차", "승용차", "트럭", "차", "vehicle", "car", "sedan", "truck"],
    "bag": ["가방", "bag"], "bicycle": ["자전거", "bicycle", "bike"], "motorcycle": ["오토바이", "motorcycle"],
    "animal": ["동물", "개", "고양이", "animal", "dog", "cat"], "package": ["택배", "상자", "package", "box"],
}
ACTION_WORDS = {
    "walking": ["걷", "걸어", "walk"], "running": ["뛰", "달리", "run"], "standing": ["서 있", "서있", "stand"],
    "sitting": ["앉", "sit"], "parked": ["주차", "park"], "carrying": ["들고", "carry"], "loitering": ["서성", "배회", "loiter"],
}
GENDER_WORDS = {"male": ["남자", "남성", " man", "male"], "female": ["여자", "여성", "woman", "female"]}


def find_word(text, table):
    """표에서 text 에 들어 있는 첫 값. 영어 낱말은 낱말 경계로, 한국어는 포함으로 본다."""
    for value, words in table.items():
        for word in words:
            if re.fullmatch(r"[a-z ]+", word):
                if re.search(r"\b%s" % re.escape(word.strip()), text):
                    return value
            elif word in text:
                return value
    return None


def parse_query(request):
    text = request.get("query", "").lower()
    try:
        now = datetime.datetime.fromisoformat(request.get("now", ""))
    except ValueError:
        now = datetime.datetime.now().astimezone()
    midnight = now.replace(hour=0, minute=0, second=0, microsecond=0)
    day = datetime.timedelta(days=1)
    time_range = None
    match = re.search(r"(\d+)\s*(일|시간|days?|hours?)\s*(전|ago)", text)
    if match:
        count = int(match.group(1))
        if match.group(2) in ("일", "day", "days"):
            time_range = (midnight - count * day, midnight - (count - 1) * day)
        else:
            time_range = (now - datetime.timedelta(hours=count), now)
    elif "그저께" in text or "그제" in text:
        time_range = (midnight - 2 * day, midnight - day)
    elif "어제" in text or "yesterday" in text:
        time_range = (midnight - day, midnight)
    elif "오늘" in text or "today" in text:
        time_range = (midnight, now)
    elif "지난주" in text or "last week" in text or "이번 주" in text or "this week" in text:
        time_range = (now - 7 * day, now)

    channel_ids = [channel["id"] for channel in request.get("channels", [])
                   if channel.get("name") and channel["name"].lower() in text]

    answer_object = {}
    kind = find_word(text, TYPE_WORDS)
    color = find_word(text, COLOR_WORDS)
    action = find_word(text, ACTION_WORDS)
    gender = find_word(text, GENDER_WORDS)
    attributes = {}
    if gender:
        kind = "person"
        attributes["gender"] = gender
    if color:
        if kind == "person" and re.search(r"바지|치마|하의|pants|skirt", text):
            attributes["lower_color"] = color
        elif kind == "person" and re.search(r"옷|상의|셔츠|티|shirt|jacket|top", text):
            attributes["upper_color"] = color
        else:
            attributes["color"] = color
    attributes["made_up_attribute"] = "x"   # 엔진이 모르는 속성을 빼는지 보기 위한 값
    if kind:
        answer_object["type"] = kind
    if action:
        answer_object["action"] = action
    if kind or action or len(attributes) > 1:
        answer_object["attributes"] = attributes

    keywords = [word for word in ("backpack", "air conditioner", "door") if word in text]
    if "배낭" in text or "백팩" in text:
        keywords.append("backpack")
    answer = {
        "channel_ids": channel_ids,
        "objects": [answer_object] if answer_object else [],
        "keywords": keywords,
        "free_text": request.get("query", ""),
        "confidence": 0.9 if answer_object else 0.3,
    }
    if time_range:
        answer["time"] = {"from": time_range[0].isoformat(), "to": time_range[1].isoformat()}
    return answer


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


class Handler(BaseHTTPRequestHandler):
    count = 0
    options = None

    def log_message(self, fmt, *args):
        sys.stderr.write("fake_analyzer: " + fmt % args + "\n")

    def reply(self, status, body, content_type="application/json"):
        data = body if isinstance(body, bytes) else json.dumps(body).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        if self.path == "/v1/health":
            self.reply(200, {"status": "ok", "models": {"vlm": "fake", "embed": None, "llm": None},
                             "gpu": None, "queue_depth": 0})
        else:
            self.reply(404, {"error": "not found"})

    def do_POST(self):
        length = int(self.headers.get("Content-Length", "0"))
        raw = self.rfile.read(length)
        if self.path == "/v1/parse_query":
            if self.options.delay > 0:
                time.sleep(self.options.delay / 1000.0)
            if self.options.mode == "http503":
                self.reply(503, {"error": "busy"})
            elif self.options.mode == "bad-json":
                self.reply(200, b"this is not json", "text/plain")
            else:
                try:
                    self.reply(200, parse_query(json.loads(raw)))
                except Exception as error:   # noqa: BLE001 (시험 도구)
                    self.reply(400, {"error": "bad request: %s" % error})
            return
        if self.path != "/v1/analyze":
            self.reply(404, {"error": "not found"})
            return
        started = time.time()
        if self.options.delay > 0:
            time.sleep(self.options.delay / 1000.0)
        mode = self.options.mode
        if mode == "http503":
            self.reply(503, {"error": "busy"})
            return
        if mode == "http400":
            self.reply(400, {"error": "bad request"})
            return
        if mode == "bad-json":
            self.reply(200, b"this is not json", "text/plain")
            return
        try:
            request = json.loads(raw)
            size = jpeg_size(base64.b64decode(request["image_b64"]))
        except Exception as error:   # noqa: BLE001 (시험 도구)
            self.reply(400, {"error": "bad request: %s" % error})
            return
        if not size:
            self.reply(400, {"error": "image_b64 is not a JPEG"})
            return
        width, height = size
        if mode == "bad-frame":
            width, height = width // 2, height // 2

        Handler.count += 1
        scene = SCENES[(Handler.count - 1) % len(SCENES)]
        objects = []
        for item in scene["objects"]:
            entry = {key: value for key, value in item.items() if key != "box"}
            box = item["box"]
            entry["bbox"] = None if box is None else {
                "x": int(box[0] * width), "y": int(box[1] * height),
                "w": int(box[2] * width), "h": int(box[3] * height)}
            objects.append(entry)
        self.reply(200, {
            "schema_version": request.get("schema_version", 1),
            "channel_id": request.get("channel_id"),
            "captured_at": request.get("ts"),
            "frame": {"width": width, "height": height},
            "scene": {"summary": scene["summary"], "location_type": "indoor", "lighting": "day",
                      "weather": "unknown", "crowd_level": "low" if objects else "none"},
            "objects": objects,
            "events": scene["events"],
            "tags": scene["tags"],
            "anomaly": ({"flag": True, "reason": "A person is lying on the floor."}
                        if self.options.anomaly_every > 0 and Handler.count % self.options.anomaly_every == 0
                        else {"flag": False, "reason": ""}),
            "model": {"name": "fake-analyzer", "prompt_version": request.get("prompt_version", ""),
                      "latency_ms": int((time.time() - started) * 1000)},
        })


def main():
    parser = argparse.ArgumentParser(description="Fake Analyzer for testing the VMS engine (no VLM).")
    parser.add_argument("--port", type=int, default=8700)
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--delay", type=int, default=0, help="milliseconds to wait before answering")
    parser.add_argument("--mode", default="ok", choices=["ok", "bad-frame", "bad-json", "http400", "http503"])
    parser.add_argument("--duration", type=int, default=0, help="exit after N seconds (0 = run until stopped)")
    parser.add_argument("--anomaly-every", type=int, default=0, help="every Nth answer reports an anomaly (0 = never)")
    Handler.options = parser.parse_args()
    server = ThreadingHTTPServer((Handler.options.host, Handler.options.port), Handler)
    sys.stderr.write("fake_analyzer: listening on http://%s:%d (mode %s)\n"
                     % (Handler.options.host, Handler.options.port, Handler.options.mode))
    if Handler.options.duration > 0:
        import threading
        threading.Timer(Handler.options.duration, server.shutdown).start()
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
