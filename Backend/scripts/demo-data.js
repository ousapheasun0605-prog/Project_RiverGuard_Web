// Demo data for report screenshots (Missions + Analytics pages).
//
//   node scripts/demo-data.js add     replace demo data (safe to repeat)
//   node scripts/demo-data.js clear   remove ALL demo data, real data untouched
//
// Everything it makes is tagged: mission codes start with "DEMO-",
// users have emails ending in "@demo.riverguard.local",
// image storage keys start with "demo/".
import "dotenv/config";
import bcrypt from "bcryptjs";
import crypto from "node:crypto";
import prisma from "../src/config/prisma.js";

const PREFIX = "DEMO-";
const USER_DOMAIN = "@demo.riverguard.local";

// Fixed seed so the numbers look the same every time.
let s = 20261204;
const rnd = () => ((s = (s * 1664525 + 1013904223) % 4294967296) / 4294967296);
const between = (a, b) => a + rnd() * (b - a);
const int = (a, b) => Math.floor(between(a, b + 1));
const pick = (arr) => arr[Math.floor(rnd() * arr.length)];

// Water line along the Tonle Sap, Sisowath Quay (Phnom Penh), south -> north.
const RIVER = [
  [11.5605, 104.9352],
  [11.5640, 104.9340],
  [11.5675, 104.9327],
  [11.5710, 104.9311],
  [11.5745, 104.9290],
  [11.5780, 104.9271],
  [11.5815, 104.9255],
  [11.5850, 104.9243],
];
const AREAS = ["Sisowath Quay", "Royal Palace bank", "Night Market bank", "Wat Ounalom bank", "Chroy Changvar bridge"];

const TEAM = [
  { name: "Kry Menghong", email: `menghong${USER_DOMAIN}` },
  { name: "Lam Kimhor", email: `kimhor${USER_DOMAIN}` },
  { name: "Hen Sopanha", email: `sopanha${USER_DOMAIN}` },
  { name: "Sun Ousaphea", email: `ousaphea${USER_DOMAIN}` },
];

// Weights for detected trash classes.
const CLASSES = [
  ["bottle", 0.38],
  ["bag", 0.32],
  ["container", 0.17],
  ["cup", 0.13],
];
const pickClass = () => {
  let r = rnd();
  for (const [c, w] of CLASSES) if ((r -= w) <= 0) return c;
  return "bottle";
};

const M_PER_DEG = 111320;

// Point along the river polyline at fraction t (0..1), shifted east into the water.
function riverPoint(t, offsetM) {
  const seg = Math.min(RIVER.length - 2, Math.floor(t * (RIVER.length - 1)));
  const f = t * (RIVER.length - 1) - seg;
  const [a, b] = [RIVER[seg], RIVER[seg + 1]];
  const lat = a[0] + (b[0] - a[0]) * f;
  const lon = a[1] + (b[1] - a[1]) * f;
  return [lat, lon + offsetM / (M_PER_DEG * Math.cos((lat * Math.PI) / 180))];
}

function bearing(a, b) {
  const dLon = ((b[1] - a[1]) * Math.PI) / 180;
  const [la, lb] = [(a[0] * Math.PI) / 180, (b[0] * Math.PI) / 180];
  const y = Math.sin(dLon) * Math.cos(lb);
  const x = Math.cos(la) * Math.sin(lb) - Math.sin(la) * Math.cos(lb) * Math.cos(dLon);
  return (((Math.atan2(y, x) * 180) / Math.PI) + 360) % 360;
}

async function clear() {
  const missions = await prisma.mission.findMany({
    where: { missionCode: { startsWith: PREFIX } },
    select: { id: true },
  });
  const ids = missions.map((m) => m.id);
  const users = await prisma.user.findMany({
    where: { email: { endsWith: USER_DOMAIN } },
    select: { id: true },
  });
  const userIds = users.map((u) => u.id);

  await prisma.detection.deleteMany({ where: { image: { missionId: { in: ids } } } });
  await prisma.image.deleteMany({ where: { missionId: { in: ids } } });
  await prisma.telemetry.deleteMany({ where: { missionId: { in: ids } } });
  await prisma.command.deleteMany({
    where: { OR: [{ missionId: { in: ids } }, { issuedByUserId: { in: userIds } }] },
  });
  await prisma.mission.deleteMany({ where: { id: { in: ids } } });
  await prisma.controlLog.deleteMany({ where: { userId: { in: userIds } } });
  await prisma.user.deleteMany({ where: { id: { in: userIds } } });
  console.log(`Demo data removed: ${ids.length} missions, ${userIds.length} demo users.`);
}

async function add() {
  await clear();

  await prisma.robot.upsert({
    where: { id: 1 },
    update: {},
    create: { id: 1, name: process.env.ROBOT_NAME || "RiverGuard-01", status: "UNKNOWN" },
  });

  const hash = await bcrypt.hash(crypto.randomBytes(24).toString("hex"), 10);
  const users = [];
  for (const u of TEAM) {
    users.push(await prisma.user.create({ data: { ...u, passwordHash: hash, role: "OPERATOR" } }));
  }

  // ~3 weeks of missions, Nov 13 - Dec 3 2026, Phnom Penh daytime (UTC+7).
  const days = [13, 14, 16, 17, 19, 20, 21, 23, 24, 25, 26, 27, 28, 30, 31, 32, 33];
  const statuses = { 4: "STOPPED", 9: "FAILED", 13: "STOPPED" };
  let n = 0;
  let totalPoints = 0;
  let totalDet = 0;

  for (const [i, day] of days.entries()) {
    const perDay = day === 26 || day === 32 ? 2 : 1;
    for (let k = 0; k < perDay; k += 1) {
      n += 1;
      const status = statuses[i] && k === 0 ? statuses[i] : "COMPLETED";
      const month = day > 30 ? 11 : 10; // JS months: 10 = Nov, 11 = Dec
      const date = day > 30 ? day - 30 : day;
      const localHour = k === 0 ? between(7, 10) : between(14, 16.5);
      const startedAt = new Date(Date.UTC(2026, month, date, 0, 0, 0) + (localHour - 7) * 3600e3);

      // Route: A -> B along the river, wait, back to A (lawnmower offset into the water).
      const t0 = between(0.0, 0.55);
      const len = between(0.18, 0.45);
      const legs = status === "COMPLETED" ? 2 : 1;
      const cut = status === "COMPLETED" ? 1 : between(0.35, 0.75);
      const speed = between(0.45, 0.85); // m/s
      const stepS = 5;
      const trackM = len * 2600 * legs * cut; // polyline is ~2.6 km
      const travelS = trackM / speed;
      const waitS = status === "COMPLETED" ? between(300, 600) : 0;
      const points = Math.max(20, Math.round(travelS / stepS));
      const waitPts = Math.round(waitS / stepS);

      let battery = between(92, 100);
      const drain = between(0.010, 0.016); // % per 5 s while moving
      const offBase = between(25, 45);
      const telemetry = [];
      let prev = null;
      let tS = 0;

      const push = (p, spd) => {
        const lat = p[0] + (rnd() - 0.5) * 0.00002;
        const lon = p[1] + (rnd() - 0.5) * 0.00002;
        const head = prev ? bearing(prev, [lat, lon]) : 0;
        telemetry.push({
          latitude: Number(lat.toFixed(6)),
          longitude: Number(lon.toFixed(6)),
          speed: Number(spd.toFixed(2)),
          batteryLevel: Number(battery.toFixed(1)),
          heading: Number(head.toFixed(1)),
          recordedAt: new Date(startedAt.getTime() + tS * 1000),
        });
        prev = [lat, lon];
        tS += stepS;
      };

      const legPts = Math.round(points / legs);
      for (let p = 0; p < legPts; p += 1) {
        const t = t0 + len * (legs === 1 ? cut : 1) * (p / legPts);
        const off = offBase + 15 * Math.sin(p / 9);
        battery -= drain * between(0.8, 1.2);
        push(riverPoint(Math.min(1, t), off), speed * between(0.85, 1.15));
      }
      if (status === "COMPLETED") {
        const B = riverPoint(Math.min(1, t0 + len), offBase);
        for (let p = 0; p < waitPts; p += 1) {
          battery -= drain * 0.15;
          push(B, between(0, 0.08));
        }
        for (let p = 0; p < legPts; p += 1) {
          const t = t0 + len * (1 - p / legPts);
          const off = offBase + 10 + 15 * Math.cos(p / 9);
          battery -= drain * between(0.8, 1.2);
          push(riverPoint(Math.min(1, t), off), speed * between(0.85, 1.15));
        }
      }

      const endedAt = telemetry[telemetry.length - 1].recordedAt;
      const user = pick(users);
      const code = `${PREFIX}${String(2026)}${String(month + 1).padStart(2, "0")}${String(date).padStart(2, "0")}-${String(n).padStart(2, "0")}`;
      const area = pick(AREAS);

      const mission = await prisma.mission.create({
        data: {
          missionCode: code,
          name: `${area} cleanup ${n}`,
          status,
          startedAt,
          endedAt,
          initiatedByUserId: user.id,
          robotId: 1,
          createdAt: startedAt,
        },
      });

      await prisma.telemetry.createMany({
        data: telemetry.map((row) => ({ ...row, missionId: mission.id })),
      });
      totalPoints += telemetry.length;

      // Commands
      const at = (sec) => new Date(startedAt.getTime() + sec * 1000);
      const cmds = [
        { type: "START_MISSION", status: "ACKNOWLEDGED", createdAt: at(-8), sentAt: at(-7), acknowledgedAt: at(-2),
          payload: { lines: ["target " + telemetry[legPts - 1].latitude + " " + telemetry[legPts - 1].longitude, "go"] } },
      ];
      if (status === "COMPLETED") {
        cmds.push({ type: "RETURN_HOME", status: "ACKNOWLEDGED", createdAt: at(legPts * stepS + waitPts * stepS),
          sentAt: at(legPts * stepS + waitPts * stepS + 1), acknowledgedAt: at(legPts * stepS + waitPts * stepS + 4),
          payload: { lines: ["rth"] } });
      } else if (status === "STOPPED") {
        cmds.push({ type: "STOP_MISSION", status: "ACKNOWLEDGED", createdAt: endedAt, sentAt: endedAt,
          acknowledgedAt: new Date(endedAt.getTime() + 3000), payload: { text: "Stopped by operator (boat traffic)" } });
      } else {
        cmds.push({ type: "EMERGENCY_STOP", status: "TIMED_OUT", createdAt: endedAt, sentAt: endedAt, attemptCount: 3,
          lastError: "No reply from boat (4G signal lost)" });
      }
      for (const c of cmds) {
        await prisma.command.create({ data: { ...c, issuedByUserId: user.id, missionId: mission.id } });
      }

      // Camera images + trash detections
      const items = status === "COMPLETED" ? int(14, 42) : int(4, 14);
      let left = items;
      let img = 0;
      while (left > 0) {
        const inImg = Math.min(left, int(1, 4));
        left -= inImg;
        img += 1;
        const tp = telemetry[Math.floor(rnd() * telemetry.length)];
        await prisma.image.create({
          data: {
            missionId: mission.id,
            fileName: `${code}_${String(img).padStart(3, "0")}.jpg`,
            storageKey: `demo/${code}/${String(img).padStart(3, "0")}.jpg`,
            mimeType: "image/jpeg",
            fileSize: int(90000, 180000),
            width: 768,
            height: 432,
            capturedAt: tp.recordedAt,
            createdAt: tp.recordedAt,
            detections: {
              create: Array.from({ length: inImg }, () => {
                const w = between(0.05, 0.2);
                const h = between(0.05, 0.2);
                return {
                  category: pickClass(),
                  confidence: Number(between(0.52, 0.94).toFixed(2)),
                  boundingBox: { x: Number(between(0, 1 - w).toFixed(3)), y: Number(between(0.3, 1 - h).toFixed(3)),
                    w: Number(w.toFixed(3)), h: Number(h.toFixed(3)) },
                  createdAt: tp.recordedAt,
                };
              }),
            },
          },
        });
      }
      totalDet += items;
    }
  }

  console.log(`Demo data added: ${n} missions, ${totalPoints} GPS points, ${totalDet} trash detections, ${users.length} demo users.`);
  console.log("Remove later with: ./run.sh demo-clear");
}

const mode = process.argv[2] || "add";
(mode === "clear" ? clear() : add())
  .catch((e) => {
    console.error("Demo data failed:", e.message);
    process.exitCode = 1;
  })
  .finally(() => prisma.$disconnect());
