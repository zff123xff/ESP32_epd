from __future__ import annotations

import json
import os
import uuid
from dataclasses import asdict, dataclass
from pathlib import Path

from dotenv import load_dotenv
from fastapi import FastAPI, File, Form, UploadFile
from fastapi import HTTPException
from fastapi.middleware.cors import CORSMiddleware
from fastapi.responses import HTMLResponse
from fastapi.staticfiles import StaticFiles
from huaweicloudsdkcore.auth.credentials import BasicCredentials, DerivedCredentials
from huaweicloudsdkcore.exceptions import exceptions
from huaweicloudsdkcore.region.region import Region as CoreRegion
from huaweicloudsdkiotda.v5 import CreateMessageRequest, DeviceMessageRequest, IoTDAClient
from obs import ObsClient
from PIL import Image, ImageOps
from pydantic import BaseModel

ROOT = Path(__file__).resolve().parent
DATA_DIR = ROOT / "data"
UPLOAD_DIR = DATA_DIR / "uploads"
RENDER_DIR = DATA_DIR / "rendered"
DB_FILE = DATA_DIR / "state.json"
WEB_DIR = ROOT.parent / "local_web"

load_dotenv(ROOT / ".env")

WIDTH = 122
HEIGHT = 250
ROW_BYTES = (WIDTH + 7) // 8
FRAME_BYTES = ROW_BYTES * HEIGHT
THRESHOLD = 140

for path in (DATA_DIR, UPLOAD_DIR, RENDER_DIR):
    path.mkdir(parents=True, exist_ok=True)


@dataclass
class Task:
    task_id: str
    device_id: str
    image_path: str
    expected_bytes: int
    image_url: str
    metadata_url: str
    storage: str = "hwcloud_obs"
    delivery_method: str = "iotda_message"
    state: str = "pending"
    detail: str = "created"
    version: int = 1


class TinyDB:
    def __init__(self, db_file: Path):
        self.db_file = db_file
        self.data = {"tasks": {}, "devices": {}}
        self.load()

    def load(self) -> None:
        if self.db_file.exists():
            self.data = json.loads(self.db_file.read_text(encoding="utf-8"))
        if "tasks" not in self.data or not isinstance(self.data["tasks"], dict):
            self.data["tasks"] = {}
        if "devices" not in self.data or not isinstance(self.data["devices"], dict):
            self.data["devices"] = {}

    def save(self) -> None:
        self.db_file.write_text(json.dumps(self.data, ensure_ascii=False, indent=2), encoding="utf-8")

    def upsert_task(self, task: Task) -> None:
        self.data["tasks"][task.task_id] = asdict(task)
        self.save()

    def upsert_device(self, device_id: str, updates: dict) -> None:
        current = self.data["devices"].get(device_id, {"device_id": device_id})
        current.update({key: value for key, value in updates.items() if value is not None})
        self.data["devices"][device_id] = current
        self.save()

    def update_task_status(
        self,
        task_id: str,
        *,
        state: str,
        detail: str | None = None,
        version: int | None = None,
        device_id: str | None = None,
    ) -> dict:
        task = self.data["tasks"].get(task_id)
        if not task:
            task = {
                "task_id": task_id,
                "device_id": device_id or "",
                "image_path": "",
                "expected_bytes": 0,
                "state": "pending",
                "detail": "created by report",
                "version": version or 1,
            }
        elif device_id and not task.get("device_id"):
            task["device_id"] = device_id

        task["state"] = state
        if detail is not None:
            task["detail"] = detail
        if version is not None:
            task["version"] = version

        self.data["tasks"][task_id] = task
        self.save()
        return task


DB = TinyDB(DB_FILE)


class DeviceReport(BaseModel):
    device_id: str
    task_id: str
    state: str
    detail: str | None = None
    version: int = 1
    ip: str | None = None
    rssi: int | None = None


class DeviceHeartbeat(BaseModel):
    device_id: str
    ip: str | None = None
    rssi: int | None = None
    last_task_id: str | None = None
    last_state: str | None = None
    detail: str | None = None


class HuaweiObsPublisher:
    def __init__(self) -> None:
        self.server = os.getenv("HWCLOUD_OBS_SERVER", "").strip()
        self.bucket_name = os.getenv("HWCLOUD_OBS_BUCKET", "").strip()
        self.access_key_id = os.getenv("HWCLOUD_OBS_ACCESS_KEY_ID", "").strip()
        self.secret_access_key = os.getenv("HWCLOUD_OBS_SECRET_ACCESS_KEY", "").strip()
        self.prefix = os.getenv("HWCLOUD_OBS_PREFIX", "epd").strip().strip("/")
        self.public_base_url = os.getenv("HWCLOUD_OBS_PUBLIC_BASE_URL", "").strip().rstrip("/")
        self.signed_url_expires = int(os.getenv("HWCLOUD_OBS_SIGNED_URL_EXPIRES", "86400").strip() or "86400")
        self.enabled = all(
            [
                self.server,
                self.bucket_name,
                self.access_key_id,
                self.secret_access_key,
            ]
        )
        self.client = None
        if self.enabled:
            self.client = ObsClient(
                access_key_id=self.access_key_id,
                secret_access_key=self.secret_access_key,
                server=self.server,
            )

    def object_key(self, *parts: str) -> str:
        joined = "/".join(str(part).strip("/") for part in parts if str(part).strip("/"))
        return f"{self.prefix}/{joined}" if self.prefix else joined

    def build_public_url(self, key: str) -> str:
        if self.public_base_url:
            return f"{self.public_base_url}/{key}"
        return ""

    def build_download_url(self, key: str) -> str:
        if not self.enabled or not self.client:
            raise RuntimeError("huawei obs is not configured")

        result = self.client.createSignedUrl(
            "GET",
            bucketName=self.bucket_name,
            objectKey=key,
            expires=self.signed_url_expires,
        )
        signed_url = result.get("signedUrl", "") if hasattr(result, "get") else ""
        if signed_url:
            return signed_url

        public_url = self.build_public_url(key)
        if public_url:
            return public_url
        raise RuntimeError("failed to create obs signed url")

    def put_bytes(self, key: str, payload: bytes) -> str:
        if not self.enabled or not self.client:
            raise RuntimeError("huawei obs is not configured")

        result = self.client.putContent(self.bucket_name, key, payload)
        if result.status >= 300:
            raise RuntimeError(f"obs put failed: {result.status} {getattr(result, 'errorMessage', '')}")

        object_url = getattr(result.body, "objectUrl", "")
        if object_url:
            return object_url

        public_url = self.build_public_url(key)
        if public_url:
            return public_url
        raise RuntimeError("obs put succeeded but object url is empty")

    def publish_task(
        self,
        task_id: str,
        device_id: str,
        image_bytes: bytes,
        expected_bytes: int,
        report_url: str,
        version: int = 1,
    ) -> dict:
        image_key = self.object_key("devices", device_id, "images", f"{task_id}.bin")
        metadata_key = self.object_key("devices", device_id, "latest.json")
        self.put_bytes(image_key, image_bytes)
        image_url = self.build_download_url(image_key)

        metadata = {
            "has_task": True,
            "task_id": task_id,
            "device_id": device_id,
            "version": version,
            "expected_bytes": expected_bytes,
            "image_url": image_url,
            "report_url": report_url,
            "source": "huaweicloud-obs",
        }
        self.put_bytes(
            metadata_key,
            json.dumps(metadata, ensure_ascii=False, indent=2).encode("utf-8"),
        )
        metadata_url = self.build_download_url(metadata_key)
        return {
            "image_key": image_key,
            "metadata_key": metadata_key,
            "image_url": image_url,
            "metadata_url": metadata_url,
        }


class HuaweiIoTDAAppClient:
    def __init__(self) -> None:
        self.endpoint = os.getenv("HWCLOUD_IOTDA_APP_ENDPOINT", "").strip().rstrip("/")
        self.project_id = os.getenv("HWCLOUD_IOTDA_PROJECT_ID", "").strip()
        self.instance_id = os.getenv("HWCLOUD_IOTDA_INSTANCE_ID", "").strip()
        self.region_id = os.getenv("HWCLOUD_IOTDA_REGION_ID", "cn-north-4").strip()
        self.access_key_id = os.getenv("HWCLOUD_IOTDA_ACCESS_KEY_ID", "").strip()
        self.secret_access_key = os.getenv("HWCLOUD_IOTDA_SECRET_ACCESS_KEY", "").strip()
        self.default_topic = os.getenv("HWCLOUD_IOTDA_TOPIC_FULL_NAME", "$oc/devices/69c55e7b7f2e6c302f60ed03_esp32/sys/messages/down").strip()
        self.message_name = os.getenv("HWCLOUD_IOTDA_MESSAGE_NAME", "epd_image").strip()
        self.enabled = all(
            [
                self.endpoint,
                self.project_id,
                self.access_key_id,
                self.secret_access_key,
            ]
        )
        self.client = None
        if self.enabled:
            credentials = BasicCredentials(
                self.access_key_id,
                self.secret_access_key,
                self.project_id,
            ).with_derived_predicate(DerivedCredentials.get_default_derived_predicate())
            self.client = (
                IoTDAClient.new_builder()
                .with_credentials(credentials)
                .with_region(CoreRegion(id=self.region_id, endpoint=self.endpoint))
                .build()
            )

    def send_task_message(
        self,
        device_id: str,
        task_id: str,
        image_url: str,
        metadata_url: str,
        expected_bytes: int,
        report_url: str,
        version: int = 1,
    ) -> dict:
        if not self.enabled or not self.client:
            raise RuntimeError("huawei iotda app side is not configured")

        request = CreateMessageRequest()
        request.device_id = device_id
        if self.instance_id:
            request.instance_id = self.instance_id
        request.body = DeviceMessageRequest(
            topic_full_name=self.default_topic,
            payload_format="raw",
            message={
                "task_id": task_id,
                "device_id": device_id,
                "image_url": image_url,
                "metadata_url": metadata_url,
                "expected_bytes": expected_bytes,
                "report_url": report_url,
                "version": version,
            },
            name=self.message_name,
            message_id=task_id,
        )
        try:
            response = self.client.create_message(request)
            return response.to_dict() if hasattr(response, "to_dict") else {"raw": str(response)}
        except exceptions.ClientRequestException as exc:
            raise RuntimeError(
                f"iotda send failed: {exc.status_code} {exc.error_code} {exc.error_msg}"
            ) from exc


HUAWEI_OBS = HuaweiObsPublisher()
HUAWEI_IOTDA = HuaweiIoTDAAppClient()

app = FastAPI(title="ESP32 C3 Huawei Cloud EPD Service")
app.add_middleware(
    CORSMiddleware,
    allow_origins=["*"],
    allow_credentials=True,
    allow_methods=["*"],
    allow_headers=["*"],
)

if WEB_DIR.exists():
    app.mount("/web", StaticFiles(directory=WEB_DIR, html=True), name="web")


def image_to_epd_bytes(image_path: Path, fit: str = "contain") -> bytes:
    image = Image.open(image_path).convert("L")
    target = Image.new("L", (WIDTH, HEIGHT), 255)

    if fit == "cover":
        processed = ImageOps.fit(image, (WIDTH, HEIGHT), method=Image.Resampling.LANCZOS)
    else:
        image.thumbnail((WIDTH, HEIGHT), Image.Resampling.LANCZOS)
        x = (WIDTH - image.width) // 2
        y = (HEIGHT - image.height) // 2
        target.paste(image, (x, y))
        processed = target

    mono = processed.point(lambda p: 255 if p > THRESHOLD else 0, mode="1")
    pixels = mono.load()
    packed = bytearray(FRAME_BYTES)

    for y in range(HEIGHT):
        row_base = y * ROW_BYTES
        for x in range(WIDTH):
            byte_index = row_base + (x // 8)
            bit_mask = 0x80 >> (x % 8)
            if pixels[x, y]:
                packed[byte_index] |= bit_mask
            else:
                packed[byte_index] &= 0xFF ^ bit_mask

    return bytes(packed)


def build_report_url() -> str:
    base_url = os.getenv("CLOUD_SERVER_PUBLIC_BASE_URL", "").strip().rstrip("/")
    if not base_url:
        return ""
    return f"{base_url}/device/report"


@app.get("/")
def root() -> HTMLResponse:
    html = """
    <html>
      <head><meta charset="utf-8"><title>ESP32 C3 Huawei Cloud EPD Service</title></head>
      <body>
        <h2>ESP32 C3 Huawei Cloud EPD Service</h2>
        <p>管理页面：<a href="/web/index.html">/web/index.html</a></p>
        <p>健康检查：<a href="/health">/health</a></p>
      </body>
    </html>
    """
    return HTMLResponse(html)


@app.get("/health")
def health() -> dict:
    return {
        "ok": True,
        "width": WIDTH,
        "height": HEIGHT,
        "frame_bytes": FRAME_BYTES,
        "hwcloud_obs_enabled": HUAWEI_OBS.enabled,
        "hwcloud_obs_bucket": HUAWEI_OBS.bucket_name,
        "hwcloud_obs_prefix": HUAWEI_OBS.prefix,
        "hwcloud_obs_signed_url_expires": HUAWEI_OBS.signed_url_expires,
        "hwcloud_iotda_enabled": HUAWEI_IOTDA.enabled,
        "hwcloud_iotda_endpoint": HUAWEI_IOTDA.endpoint,
        "hwcloud_iotda_topic_full_name": HUAWEI_IOTDA.default_topic,
        "cloud_server_public_base_url": os.getenv("CLOUD_SERVER_PUBLIC_BASE_URL", "").strip().rstrip("/"),
        "device_report_url": build_report_url(),
    }


@app.post("/device/report")
def device_report(report: DeviceReport) -> dict:
    task = DB.update_task_status(
        report.task_id,
        state=report.state,
        detail=report.detail,
        version=report.version,
        device_id=report.device_id,
    )
    DB.upsert_device(
        report.device_id,
        {
            "last_task_id": report.task_id,
            "last_state": report.state,
            "detail": report.detail,
            "ip": report.ip,
            "rssi": report.rssi,
        },
    )
    return {"ok": True, "task": task, "device": DB.data["devices"][report.device_id]}


@app.post("/device/heartbeat")
def device_heartbeat(heartbeat: DeviceHeartbeat) -> dict:
    DB.upsert_device(
        heartbeat.device_id,
        {
            "last_task_id": heartbeat.last_task_id,
            "last_state": heartbeat.last_state,
            "detail": heartbeat.detail,
            "ip": heartbeat.ip,
            "rssi": heartbeat.rssi,
        },
    )
    return {"ok": True, "device": DB.data["devices"][heartbeat.device_id]}


@app.post("/admin/upload")
async def admin_upload(
    device_id: str = Form(...),
    fit: str = Form("contain"),
    file: UploadFile = File(...),
) -> dict:
    if not HUAWEI_OBS.enabled:
        raise RuntimeError("huawei obs is not configured")
    if not HUAWEI_IOTDA.enabled:
        raise RuntimeError("huawei iotda app side is not configured")

    suffix = Path(file.filename or "upload.bin").suffix or ".bin"
    task_id = uuid.uuid4().hex
    upload_path = UPLOAD_DIR / f"{task_id}{suffix}"
    render_path = RENDER_DIR / f"{task_id}.bin"
    report_url = build_report_url()

    upload_path.write_bytes(await file.read())
    image_bytes = image_to_epd_bytes(upload_path, fit=fit)
    render_path.write_bytes(image_bytes)

    published = HUAWEI_OBS.publish_task(
        task_id=task_id,
        device_id=device_id,
        image_bytes=image_bytes,
        expected_bytes=FRAME_BYTES,
        report_url=report_url,
    )
    try:
        delivery_result = HUAWEI_IOTDA.send_task_message(
            device_id=device_id,
            task_id=task_id,
            image_url=published["image_url"],
            metadata_url=published["metadata_url"],
            expected_bytes=FRAME_BYTES,
            report_url=report_url,
        )
    except RuntimeError as exc:
        raise HTTPException(
            status_code=400,
            detail={
                "ok": False,
                "device_id": device_id,
                "task_id": task_id,
                "message": str(exc),
            },
        ) from exc

    task = Task(
        task_id=task_id,
        device_id=device_id,
        image_path=str(render_path.name),
        expected_bytes=FRAME_BYTES,
        image_url=published["image_url"],
        metadata_url=published["metadata_url"],
        detail="uploaded, rendered, published and sent by iotda",
    )
    DB.upsert_task(task)

    return {
        "ok": True,
        "task_id": task_id,
        "device_id": device_id,
        "image_url": published["image_url"],
        "metadata_url": published["metadata_url"],
        "report_url": report_url,
        "storage": "hwcloud_obs",
        "delivery_method": "iotda_message",
        "delivery_result": delivery_result,
        "expected_bytes": FRAME_BYTES,
    }


@app.get("/admin/tasks")
def admin_tasks() -> dict:
    return {"tasks": list(DB.data["tasks"].values())}


@app.get("/admin/devices")
def admin_devices() -> dict:
    return {"devices": list(DB.data["devices"].values())}
