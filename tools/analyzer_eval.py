#!/usr/bin/env python3
"""Analyzer 평가 도구: 그림들과 질문들을 Analyzer 서비스에 보내고 결과를 HTML 보고서 한 장으로 만든다.

VMS 를 돌리지 않고 Analyzer(모델, 프롬프트)만 볼 때 쓴다. 실제 모델을 처음 붙였을 때, 모델이나 프롬프트를 바꿨을 때
(doc/intelligent-vms-research.md 13절의 평가). 파이썬 표준 라이브러리만 쓴다.

    py tools/analyzer_eval.py --url http://127.0.0.1:8700 --images "C:/.../captures/**/*_t.jpg" --limit 40 --out report.html

    --images <glob|폴더>   JPEG 들. 폴더를 주면 그 아래의 *.jpg 전부(_t.jpg 썸네일은 뺀다). 여러 번 줄 수 있다
    --limit <n>            그림 수 한도 (고르게 뽑는다). 기본 50
    --queries <파일|default|none>   질문 목록(한 줄에 하나, # 은 주석). default 는 이 파일의 DEFAULT_QUERIES
    --labels <json>        정답 파일 (아래). 있으면 맞은 비율을 낸다
    --channel-name <이름>  hints.channel_name 으로 보낼 값
    --out <html>           보고서. 기본 analyzer_eval.html. 그림을 담으므로 수 MB 가 될 수 있다
    --json <파일>          원자료(응답 전체)도 JSON 으로 남긴다

보고서에 나오는 것:
  - 요약: 성공/실패 수, 한 장의 시간(평균·중앙값·95 %·최대), 그 속도로 감당되는 채널 수(캡처 간격 30초 기준),
    객체 종류별 수, 값이 unknown 인 비율(필드별), 상자가 없는(bbox null) 객체의 비율.
  - 그림마다: 상자를 그린 그림, 요약, 객체 표, 걸린 시간. 상자가 객체와 맞는지 눈으로 본다.
  - 질문마다: 해석된 기간·카메라·객체·키워드. 상대 시간이 맞는지 본다.

정답 파일(선택)의 모양: 파일 이름 → 그 그림에 있어야 하는 것. 적은 항목만 채점한다.
    { "101500_123.jpg": { "types": ["person", "vehicle"], "colors": ["yellow"], "lighting": "day" } }
  types: 그 종류의 객체가 하나는 있어야 한다. colors: 그 색이 어느 객체의 색으로든 나와야 한다.
TODO(analyzer): 정답을 객체 단위(상의 색, 행동, 상자 IoU)로 채점하는 일은 실제 평가셋(200~300장)을 만들 때 넓힌다.
"""
import argparse
import base64
import datetime
import glob
import html
import json
import os
import statistics
import sys
import time
import urllib.error
import urllib.request

DEFAULT_QUERIES = [
    "어제 노란색 옷 입고 걸어가는 남자",
    "오늘 오후에 흰색 차",
    "3일 전 빨간 가방 든 사람",
    "지난 주말 주차장에 트럭",
    "어젯밤 뛰어가는 사람",
    "2시간 전 배낭 멘 여자",
    "이번 주에 자전거",
    "검은 옷 입은 사람 두 명",
    "a man in a blue jacket yesterday afternoon",
    "white SUV parked this morning",
    "昨天穿红色衣服的人",
]


def post(url, body, timeout):
    request = urllib.request.Request(url, data=json.dumps(body).encode("utf-8"), headers={"Content-Type": "application/json"})
    started = time.time()
    try:
        with urllib.request.urlopen(request, timeout=timeout) as response:
            return response.status, json.loads(response.read()), time.time() - started
    except urllib.error.HTTPError as error:
        try:
            detail = json.loads(error.read())
        except ValueError:
            detail = {"error": "HTTP %d" % error.code}
        return error.code, detail, time.time() - started
    except (urllib.error.URLError, OSError, ValueError) as error:
        return 0, {"error": str(error)}, time.time() - started


def find_images(patterns, limit):
    files = []
    for pattern in patterns:
        if os.path.isdir(pattern):
            found = glob.glob(os.path.join(pattern, "**", "*.jpg"), recursive=True)
            found = [f for f in found if not f.endswith("_t.jpg")]
        else:
            found = glob.glob(pattern, recursive=True)
        files.extend(found)
    files = sorted(set(files))
    if limit > 0 and len(files) > limit:
        step = len(files) / float(limit)   # 한쪽에 몰리지 않게 고르게 뽑는다
        files = [files[int(i * step)] for i in range(limit)]
    return files


def object_colors(item):
    attributes = item.get("attributes") or {}
    return [attributes.get(k) for k in ("color", "upper_color", "lower_color") if attributes.get(k) not in (None, "", "unknown")]


def grade(result, label):
    """정답과 견준 (맞은 수, 전체 수, 틀린 것의 설명)."""
    hits, total, misses = 0, 0, []
    objects = result.get("objects") or []
    types = {o.get("type") for o in objects}
    colors = {c for o in objects for c in object_colors(o)}
    for wanted in label.get("types", []):
        total += 1
        if wanted in types:
            hits += 1
        else:
            misses.append("no %s" % wanted)
    for wanted in label.get("colors", []):
        total += 1
        if wanted in colors:
            hits += 1
        else:
            misses.append("no %s" % wanted)
    if "lighting" in label:
        total += 1
        if (result.get("scene") or {}).get("lighting") == label["lighting"]:
            hits += 1
        else:
            misses.append("lighting is %s" % (result.get("scene") or {}).get("lighting"))
    return hits, total, misses


def percentile(values, fraction):
    ordered = sorted(values)
    return ordered[min(len(ordered) - 1, int(len(ordered) * fraction))]


def esc(value):
    return html.escape(str(value))


def image_block(entry):
    """그림 한 장의 HTML: 상자를 겹쳐 그린 그림과 결과."""
    result = entry["result"]
    parts = ['<div class="item">']
    parts.append('<div class="pic"><img src="data:image/jpeg;base64,%s">' % entry["b64"])
    frame = (result or {}).get("frame") or {}
    width, height = frame.get("width") or 0, frame.get("height") or 0
    if result and width and height:
        for index, item in enumerate(result.get("objects") or []):
            box = item.get("bbox")
            if box:
                parts.append('<div class="box" style="left:%.2f%%;top:%.2f%%;width:%.2f%%;height:%.2f%%"><span>%d</span></div>'
                             % (100.0 * box["x"] / width, 100.0 * box["y"] / height,
                                100.0 * box["w"] / width, 100.0 * box["h"] / height, index + 1))
    parts.append('</div><div class="text">')
    parts.append('<div class="name">%s &nbsp; %.1f s</div>' % (esc(entry["name"]), entry["seconds"]))
    if not result:
        parts.append('<div class="bad">HTTP %s: %s</div>' % (entry["status"], esc(entry["error"])))
    else:
        scene = result.get("scene") or {}
        parts.append('<div class="summary">%s</div>' % esc(scene.get("summary", "")))
        parts.append('<div class="scene">%s</div>' % esc(", ".join(
            "%s: %s" % (k, scene.get(k)) for k in ("location_type", "lighting", "weather", "crowd_level"))))
        if result.get("objects"):
            parts.append("<table><tr><th>#</th><th>type</th><th>attributes</th><th>action</th><th>direction</th><th>bbox</th></tr>")
            for index, item in enumerate(result["objects"]):
                attributes = ", ".join("%s=%s" % (k, v if not isinstance(v, list) else "+".join(v))
                                       for k, v in (item.get("attributes") or {}).items())
                box = item.get("bbox")
                count = " x%d" % item["count"] if item.get("count", 1) > 1 else ""
                parts.append("<tr><td>%d</td><td>%s%s</td><td>%s</td><td>%s</td><td>%s</td><td>%s</td></tr>" % (
                    index + 1, esc(item.get("type")), count, esc(attributes), esc(item.get("action")),
                    esc(item.get("direction")),
                    "%d,%d %dx%d" % (box["x"], box["y"], box["w"], box["h"]) if box else '<span class="bad">none</span>'))
            parts.append("</table>")
        else:
            parts.append('<div class="scene">no objects</div>')
        extra = []
        if result.get("events"):
            extra.append("events: " + ", ".join(result["events"]))
        if (result.get("anomaly") or {}).get("flag"):
            extra.append("ANOMALY: " + str(result["anomaly"].get("reason")))
        if extra:
            parts.append('<div class="scene">%s</div>' % esc(" | ".join(extra)))
        if entry.get("grade"):
            hits, total, misses = entry["grade"]
            parts.append('<div class="%s">label: %d / %d%s</div>' % (
                "good" if hits == total else "bad", hits, total, esc(" (" + "; ".join(misses) + ")") if misses else ""))
    parts.append("</div></div>")
    return "".join(parts)


def main():
    parser = argparse.ArgumentParser(description="Send images and questions to an Analyzer service and write an HTML report.")
    parser.add_argument("--url", default="http://127.0.0.1:8700")
    parser.add_argument("--images", action="append", default=[])
    parser.add_argument("--limit", type=int, default=50)
    parser.add_argument("--queries", default="default")
    parser.add_argument("--labels", default="")
    parser.add_argument("--channel-name", default="")
    parser.add_argument("--timeout", type=int, default=180)
    parser.add_argument("--out", default="analyzer_eval.html")
    parser.add_argument("--json", default="")
    options = parser.parse_args()
    sys.stdout.reconfigure(errors="backslashreplace")
    url = options.url.rstrip("/")

    try:
        with urllib.request.urlopen(url + "/v1/health", timeout=10) as response:
            health = json.loads(response.read())
    except (urllib.error.URLError, OSError, ValueError) as error:
        print("Cannot reach the Analyzer at %s: %s" % (url, error))
        return 2
    print("Analyzer: %s, models %s" % (health.get("status"), health.get("models")))

    labels = {}
    if options.labels:
        with open(options.labels, encoding="utf-8") as file:
            labels = json.load(file)

    # --- 그림 ---
    files = find_images(options.images, options.limit)
    entries = []
    now = datetime.datetime.now().astimezone()
    for index, path in enumerate(files):
        with open(path, "rb") as file:
            data = file.read()
        b64 = base64.b64encode(data).decode("ascii")
        body = {"channel_id": "eval", "ts": now.isoformat(timespec="milliseconds"), "image_b64": b64,
                "schema_version": 1, "prompt_version": "eval", "hints": {"channel_name": options.channel_name}}
        status, answer, seconds = post(url + "/v1/analyze", body, options.timeout)
        name = os.path.basename(path)
        entry = {"name": name, "path": path, "b64": b64, "status": status, "seconds": seconds,
                 "result": answer if status == 200 else None, "error": "" if status == 200 else answer.get("error", "")}
        if status == 200 and name in labels:
            entry["grade"] = grade(answer, labels[name])
        entries.append(entry)
        print("[%d/%d] %s: %s, %.1f s" % (index + 1, len(files), name,
                                          "%d object(s)" % len(answer.get("objects") or []) if status == 200
                                          else "HTTP %s %s" % (status, answer.get("error", "")), seconds))

    # --- 질문 ---
    if options.queries == "none":
        questions = []
    elif options.queries == "default":
        questions = DEFAULT_QUERIES
    else:
        with open(options.queries, encoding="utf-8") as file:
            questions = [line.strip() for line in file if line.strip() and not line.startswith("#")]
    asked = []
    for question in questions:
        body = {"query": question, "now": now.isoformat(timespec="seconds"), "tz": "local",
                "channels": [{"id": "cam-1", "name": "Entrance"}, {"id": "cam-2", "name": "Parking"},
                             {"id": "cam-3", "name": "주차장"}]}
        status, answer, seconds = post(url + "/v1/parse_query", body, options.timeout)
        asked.append({"question": question, "status": status, "answer": answer, "seconds": seconds})
        print("? %s -> %s (%.1f s)" % (question, json.dumps(answer, ensure_ascii=False), seconds))

    # --- 집계 ---
    good = [e for e in entries if e["result"]]
    times = [e["seconds"] for e in good]
    rows = []
    rows.append(("Analyzer", "%s, status %s, models %s" % (url, health.get("status"), json.dumps(health.get("models")))))
    rows.append(("Images", "%d sent, %d ok, %d failed" % (len(entries), len(good), len(entries) - len(good))))
    if times:
        mean = statistics.mean(times)
        rows.append(("Seconds per image", "mean %.2f, median %.2f, 95 %% %.2f, max %.2f"
                     % (mean, statistics.median(times), percentile(times, 0.95), max(times))))
        # 한 번에 한 장씩 보낼 때, 캡처 간격 30초에서 밀리지 않고 받을 수 있는 채널 수 (게이팅으로 줄어드는 몫은 세지 않았다).
        rows.append(("Channels at one capture per 30 s", "%d (one request at a time; skipping unchanged scenes raises this)"
                     % int(30.0 / mean)))
    objects = [o for e in good for o in e["result"].get("objects") or []]
    if objects:
        kinds = {}
        for item in objects:
            kinds[item.get("type")] = kinds.get(item.get("type"), 0) + 1
        rows.append(("Objects", "%d: %s" % (len(objects), ", ".join("%s %d" % kv for kv in sorted(kinds.items(), key=lambda kv: -kv[1])))))
        rows.append(("Objects without a box", "%d of %d" % (sum(1 for o in objects if not o.get("bbox")), len(objects))))
        unknown = []
        people = [o for o in objects if o.get("type") == "person"]
        vehicles = [o for o in objects if o.get("type") == "vehicle"]
        for label, group, keys in (("person", people, ("gender", "age_group", "upper_color", "lower_color")),
                                   ("vehicle", vehicles, ("vehicle_type", "color"))):
            for key in keys:
                if group:
                    missing = sum(1 for o in group if (o.get("attributes") or {}).get(key, "unknown") == "unknown")
                    unknown.append("%s.%s %d%%" % (label, key, round(100.0 * missing / len(group))))
        missing_action = sum(1 for o in objects if o.get("action", "unknown") == "unknown")
        unknown.append("action %d%%" % round(100.0 * missing_action / len(objects)))
        rows.append(("Values that are unknown", ", ".join(unknown)))
    graded = [e["grade"] for e in entries if e.get("grade")]
    if graded:
        hits = sum(g[0] for g in graded)
        total = sum(g[1] for g in graded)
        rows.append(("Labels", "%d of %d expected items found (%d%%) in %d labelled image(s)"
                     % (hits, total, round(100.0 * hits / max(1, total)), len(graded))))
    if asked:
        ok = [a for a in asked if a["status"] == 200]
        rows.append(("Questions", "%d asked, %d answered%s" % (
            len(asked), len(ok), ", mean %.2f s" % statistics.mean(a["seconds"] for a in ok) if ok else "")))

    # --- 보고서 ---
    page = ['<!DOCTYPE html><html><head><meta charset="utf-8"><title>Analyzer evaluation</title><style>',
            "body{font-family:Segoe UI,Malgun Gothic,sans-serif;background:#1b1b1b;color:#ddd;margin:20px}",
            "h1{font-size:20px}h2{font-size:16px;margin-top:28px}",
            "table{border-collapse:collapse;font-size:13px}td,th{border:1px solid #444;padding:3px 8px;text-align:left;vertical-align:top}",
            ".item{display:flex;gap:14px;margin:14px 0;padding-bottom:14px;border-bottom:1px solid #333}",
            ".pic{position:relative;flex:0 0 480px;align-self:flex-start}.pic img{width:100%;display:block}",
            ".box{position:absolute;border:2px solid #ffaa00;box-sizing:border-box}",
            ".box span{position:absolute;left:0;top:0;background:#ffaa00;color:#000;font-size:11px;padding:0 3px}",
            ".name{color:#999;font-size:12px}.summary{margin:6px 0;font-size:15px}.scene{color:#aaa;font-size:13px;margin:4px 0}",
            ".bad{color:#ff6b6b}.good{color:#7bd88f}",
            "</style></head><body>",
            "<h1>Analyzer evaluation &nbsp; %s</h1><table>" % esc(now.strftime("%Y-%m-%d %H:%M"))]
    for key, value in rows:
        page.append("<tr><th>%s</th><td>%s</td></tr>" % (esc(key), esc(value)))
    page.append("</table>")
    if asked:
        page.append("<h2>Questions (now = %s)</h2><table><tr><th>question</th><th>time</th><th>cameras</th><th>objects</th>"
                    "<th>keywords</th><th>conf.</th><th>s</th></tr>" % esc(now.isoformat(timespec="minutes")))
        for item in asked:
            answer = item["answer"]
            if item["status"] != 200:
                page.append('<tr><td>%s</td><td colspan="6" class="bad">HTTP %s: %s</td></tr>'
                            % (esc(item["question"]), item["status"], esc(answer.get("error", ""))))
                continue
            when = answer.get("time") or {}
            described = "; ".join(" ".join(filter(None, [o.get("type", "?"), o.get("action", "")]
                                                  + ["%s=%s" % kv for kv in (o.get("attributes") or {}).items()]))
                                  for o in answer.get("objects") or [])
            page.append("<tr><td>%s</td><td>%s</td><td>%s</td><td>%s</td><td>%s</td><td>%s</td><td>%.1f</td></tr>" % (
                esc(item["question"]),
                esc("%s ~ %s" % (when.get("from", "")[:16], when.get("to", "")[:16])) if when else "-",
                esc(", ".join(answer.get("channel_ids") or [])) or "-", esc(described) or "-",
                esc(", ".join(answer.get("keywords") or [])) or "-", answer.get("confidence", ""), item["seconds"]))
        page.append("</table>")
    page.append("<h2>Images</h2>")
    page.extend(image_block(entry) for entry in entries)
    page.append("</body></html>")
    with open(options.out, "w", encoding="utf-8") as file:
        file.write("\n".join(page))
    print("Report: %s" % os.path.abspath(options.out))

    if options.json:
        raw = {"health": health, "images": [{k: e[k] for k in ("path", "status", "seconds", "result", "error")} for e in entries],
               "questions": asked}
        with open(options.json, "w", encoding="utf-8") as file:
            json.dump(raw, file, ensure_ascii=False, indent=1)
    return 0 if len(good) == len(entries) else 1


if __name__ == "__main__":
    sys.exit(main())
