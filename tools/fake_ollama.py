#!/usr/bin/env python3
"""가짜 Ollama: analyzer/analyzer_service.py 를 모델 없이 시험하기 위한 서버.

Ollama 의 API 가운데 Analyzer 가 쓰는 두 가지만 흉내 낸다. 그림도 질문도 보지 않고 정해진 답을 준다.

    GET  /api/tags    설치된 모델 목록 (--model 로 준 이름 하나)
    POST /api/chat    images 가 있으면 장면 설명, 없으면 질의 해석. message.content 에 JSON 글자를 담아 답한다

요청이 Analyzer 가 보내야 하는 모양인지도 본다(format 이 JSON 스키마인지, stream 이 false 인지, temperature 0).
틀리면 400 으로 답한다: Analyzer 를 고치다가 요청이 망가지면 여기서 드러난다.

    py tools/fake_ollama.py --port 11434
    py analyzer/analyzer_service.py --ollama http://127.0.0.1:11434

--mode ok          정상 (기본)
--mode sloppy      어휘 밖의 값, 틀린 상자, 모르는 카메라 id 를 섞어 답한다 → Analyzer 가 정리해야 한다
--mode garbage     JSON 이 아닌 글을 답한다 → Analyzer 는 422
--mode error       500 으로 답한다 → Analyzer 는 503
--delay <ms>       답하기 전에 기다린다

이것은 모델이 아니다. 실제 모델이 프롬프트에 어떻게 답하는지는 이것으로 알 수 없다.
"""
import argparse
import json
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

SCENE_OK = {
    "summary": "A man in a yellow t-shirt and black pants walks left to right past a parked white sedan.",
    "location_type": "parking_lot", "lighting": "day", "weather": "clear", "crowd_level": "low",
    "objects": [
        {"type": "person", "count": 1, "box_2d": [328, 462, 700, 537], "region": "center", "action": "walking",
         "direction": "left_to_right", "gender": "male", "age_group": "adult", "upper_color": "yellow",
         "upper_type": "t-shirt", "lower_color": "black", "lower_type": "pants", "accessories": ["backpack"]},
        {"type": "vehicle", "count": 1, "box_2d": [89, 37, 297, 281], "region": "top_left", "action": "parked",
         "direction": "none", "vehicle_type": "sedan", "color": "white"},
    ],
    "events": ["person_passing"], "anomaly": False, "anomaly_reason": "",
}

SCENE_SLOPPY = {
    "summary": "  Two people and something else.  ",
    "location_type": "Parking Lot", "lighting": "bright", "weather": "sunny", "crowd_level": "few",
    "objects": [
        {"type": "Person", "count": 0, "box_2d": [100, 100, 1500, 1200], "region": "middle", "action": "jogging",
         "direction": "north", "gender": "man", "age_group": "adult", "upper_color": "Light Blue",
         "lower_color": "black", "accessories": ["Backpack", "", "unknown"]},
        {"type": "drone", "count": 2, "box_2d": [500, 500, 400, 600], "region": "top", "action": "moving",
         "direction": "none", "color": "red"},
        {"type": "vehicle", "count": 1, "box_2d": "none", "region": "bottom_left", "action": "parked",
         "direction": "none", "vehicle_type": "limousine", "color": "white"},
        "not an object",
    ],
    "events": ["Person_Passing", ""], "anomaly": "no",
}

QUERY_OK = {
    "time_from": "2026-12-11T00:00:00", "time_to": "2026-12-12T00:00:00", "channel_ids": [],
    "objects": [{"type": "person", "gender": "male", "upper_color": "yellow", "action": "walking"}],
    "keywords": ["backpack"], "free_text": "a man in yellow clothes walking", "confidence": 0.9,
}

QUERY_SLOPPY = {
    "time_from": "yesterday", "time_to": "", "channel_ids": ["no-such-camera"],
    "objects": [{"type": "person", "gender": "unknown", "upper_color": "golden", "action": "strolling"},
                {"type": "spaceship"}],
    "keywords": ["Backpack", "", "a", "b", "c", "d"], "free_text": "", "confidence": 7,
}


class Handler(BaseHTTPRequestHandler):
    options = None
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):
        sys.stderr.write("fake_ollama: " + fmt % args + "\n")

    def reply(self, status, body):
        data = json.dumps(body).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        if self.path == "/api/tags":
            self.reply(200, {"models": [{"name": self.options.model}]})
        else:
            self.reply(404, {"error": "not found"})

    def do_POST(self):
        raw = self.rfile.read(int(self.headers.get("Content-Length", "0")))
        if self.path != "/api/chat":
            self.reply(404, {"error": "not found"})
            return
        if self.options.delay > 0:
            time.sleep(self.options.delay / 1000.0)
        if self.options.mode == "error":
            self.reply(500, {"error": "model runner has stopped"})
            return
        try:
            request = json.loads(raw)
            messages = request["messages"]
            problems = []
            if request.get("model") != self.options.model:
                self.reply(404, {"error": "model '%s' not found" % request.get("model")})
                return
            if request.get("stream") is not False:
                problems.append("stream must be false")
            if not isinstance(request.get("format"), dict) or request["format"].get("type") != "object":
                problems.append("format must be a JSON schema")
            if request.get("options", {}).get("temperature") != 0:
                problems.append("options.temperature must be 0")
            if len(messages) != 2 or messages[0].get("role") != "system" or messages[1].get("role") != "user":
                problems.append("messages must be [system, user]")
            if "Schema:" not in messages[0].get("content", ""):
                problems.append("the system prompt must contain the schema")
            if problems:
                self.reply(400, {"error": "; ".join(problems)})
                return
            has_image = bool(messages[1].get("images"))
        except Exception as error:   # noqa: BLE001 (시험 도구)
            self.reply(400, {"error": "bad request: %s" % error})
            return

        sloppy = self.options.mode == "sloppy"
        if has_image:
            answer = SCENE_SLOPPY if sloppy else SCENE_OK
        else:
            answer = QUERY_SLOPPY if sloppy else QUERY_OK
        content = "Sure! Here is the description you asked for" if self.options.mode == "garbage" else json.dumps(answer)
        self.reply(200, {"model": self.options.model, "message": {"role": "assistant", "content": content}, "done": True})


def main():
    parser = argparse.ArgumentParser(description="Fake Ollama for testing analyzer_service.py (no model).")
    parser.add_argument("--port", type=int, default=11434)
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--model", default="gemma3:12b")
    parser.add_argument("--mode", default="ok", choices=["ok", "sloppy", "garbage", "error"])
    parser.add_argument("--delay", type=int, default=0)
    parser.add_argument("--duration", type=int, default=0, help="exit after N seconds (0 = run until stopped)")
    Handler.options = parser.parse_args()
    server = ThreadingHTTPServer((Handler.options.host, Handler.options.port), Handler)
    server.daemon_threads = True
    sys.stderr.write("fake_ollama: listening on http://%s:%d (mode %s)\n"
                     % (Handler.options.host, Handler.options.port, Handler.options.mode))
    if Handler.options.duration > 0:
        threading.Timer(Handler.options.duration, server.shutdown).start()
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
