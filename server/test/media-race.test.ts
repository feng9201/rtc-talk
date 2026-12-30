import type { AddressInfo } from 'node:net';
import { createServer } from 'node:net';
import { pino } from 'pino';
import { afterEach, describe, expect, it, vi } from 'vitest';
import { MediaStreamTrack, RTCPeerConnection, useH264, useOPUS } from 'werift';
import type { Connection } from '../src/gateway/connection.js';
import { Signaling } from '../src/signaling.js';
import { MediaNode } from '../src/media/media-node.js';

function freePort(): Promise<number> {
  return new Promise((resolve, reject) => {
    const srv = createServer();
    srv.once('error', reject);
    srv.listen(0, '127.0.0.1', () => {
      const port = (srv.address() as AddressInfo).port;
      srv.close(() => resolve(port));
    });
  });
}

describe('MediaNode concurrent room create', () => {
  let media: MediaNode | undefined;
  const lines: { msg?: string; room?: string; router?: string; uid?: string }[] = [];

  afterEach(() => {
    media?.close();
    lines.length = 0;
  });

  async function start(): Promise<MediaNode> {
    const logger = pino(
      { level: 'info' },
      {
        write(s: string) {
          lines.push(JSON.parse(s) as (typeof lines)[number]);
        },
      },
    );
    media = await MediaNode.create({
      numWorkers: 1,
      workerBin: process.env.MEDIASOUP_WORKER_BIN,
      listenIp: '127.0.0.1',
      announcedAddress: '127.0.0.1',
      port: await freePort(),
      logger,
      onWorkerDied: () => {},
    });
    media.setAnswerHandler(() => Promise.reject(new Error('no offer expected')));
    return media;
  }

  it('creates one router when many peers join a new room together', async () => {
    const node = await start();
    const room = 'race-room';
    await Promise.all(Array.from({ length: 8 }, (_, i) => node.addPeer(room, `u${i}`, false)));
    const created = lines.filter((l) => l.msg === 'router created' && l.room === room);
    expect(created).toHaveLength(1);
    for (let i = 0; i < 8; i++) await node.setMuted(room, `u${i}`, true);
    expect(lines.some((l) => l.msg === 'setMuted: peer not in media room')).toBe(false);
    node.closeRoom(room);
    const closed = lines.filter((l) => l.msg === 'router closed' && l.room === room);
    expect(closed.map((l) => l.router)).toEqual(created.map((l) => l.router));
    expect(node.status().rooms).toBe(0);
  });

  it('discards the router if the room closes while it is being created', async () => {
    const node = await start();
    const room = 'gone';
    const pending = node.addPeer(room, 'solo', true);
    node.removePeer(room, 'solo');
    node.closeRoom(room);
    await pending;
    expect(lines.filter((l) => l.msg === 'router created')).toHaveLength(0);
    expect(lines.filter((l) => l.msg === 'router discarded' && l.room === room)).toHaveLength(1);
    expect(node.status().rooms).toBe(0);
    expect(lines.some((l) => l.msg === 'setMuted: peer not in media room')).toBe(false);
  });

  function signal(node: MediaNode) {
    const logger = pino({ enabled: false });
    const app = new Signaling({
      logger,
      media: node,
      ice: { stunUrls: [], turnUrls: [], turnTtl: 60, turnSecret: undefined },
      maxPeersLimit: 20,
      heartbeatInterval: 15,
      resumeTtlMs: 60000,
      p2pTimeoutMs: 1000,
      ringTimeoutMs: 1000,
    });
    async function client(uid: string) {
      const notify = vi.fn();
      const conn = { claims: { uid }, notify, log: logger, isOpen: true } as unknown as Connection;
      const req = (method: string, data: unknown) =>
        app.connectionHandlers.onRequest(conn, { v: 1, type: 'req', id: 'test', method, data });
      await req('session.hello', { client: { platform: 'linux', version: '1' } });
      return { req, notify, join: (room_id: string) => req('room.join', { room_id }) };
    }
    return { app, client };
  }

  async function audioOffer() {
    const pc = new RTCPeerConnection({ iceServers: [], codecs: { audio: [useOPUS()] } });
    try {
      pc.addTrack(new MediaStreamTrack({ kind: 'audio' }));
      return (await pc.createOffer()).sdp;
    } finally {
      await pc.close();
    }
  }

  it('unwinds failed router creation and accepts a fresh join without an orphan rejection', async () => {
    const node = await start();
    const { app, client } = signal(node);
    try {
      const a = await client('alice');
      vi.spyOn(node['pool'].list()[0]!, 'createRouter').mockRejectedValueOnce(new Error('router fault'));
      await expect(a.join('retry')).rejects.toThrow('router fault');
      await new Promise<void>((resolve) => setImmediate(resolve));
      expect(app.sessions.ofUid('alice')?.roomId).toBeNull();
      expect(app.rooms.get('retry')).toBeUndefined();
      expect(node.status().rooms).toBe(0);
      await expect(a.join('retry')).resolves.toMatchObject({ room: { role: 'host' } });
    } finally {
      app.close();
    }
  });

  it.each(['alice', 'bob'])('isolates a replacement room while its old router is pending for %s', async (uid) => {
    const node = await start();
    const { app, client } = signal(node);
    try {
      const a = await client('alice');
      const b = uid === 'alice' ? a : await client(uid);
      const pending = expect(a.join('again')).rejects.toMatchObject({ code: 409 });
      await a.req('room.leave', { room_id: 'again' });
      await b.join('again');
      await pending;
      expect(app.rooms.get('again')?.members.get(uid)?.role).toBe('host');
      expect(node.status().rooms).toBe(1);
      await b.req('sfu.publish', { sdp: await audioOffer() });
      expect(node['rooms'].get('again')?.peers.get(uid)?.micProducer).toBeDefined();
      await b.req('room.leave', { room_id: 'again' });
      expect(node.status().rooms).toBe(0);
    } finally {
      app.close();
    }
  });

  it('compensates only the failed join and promotes the remaining member', async () => {
    const node = await start();
    const { app, client } = signal(node);
    try {
      const a = await client('alice'),
        b = await client('bob');
      let fail!: () => void;
      const gate = new Promise<void>((resolve) => {
        fail = resolve;
      });
      vi.spyOn(node, 'addPeer').mockImplementationOnce(async () => {
        await gate;
        throw new Error('peer fault');
      });
      const pending = expect(a.join('room')).rejects.toThrow('peer fault');
      await b.join('room');
      fail();
      await pending;
      expect(app.rooms.get('room')?.members.get('bob')?.role).toBe('host');
      expect(b.notify).toHaveBeenCalledWith('room.peerLeft', expect.objectContaining({ uid: 'alice' }));
      await a.join('room');
      expect(app.rooms.get('room')?.members.size).toBe(2);
    } finally {
      app.close();
    }
  });

  it('serializes simultaneous first publishes and releases the only send transport', async () => {
    const node = await start();
    await node.addPeer('room', 'alice', true);
    const room = node['rooms'].get('room')!;
    const sdp = await audioOffer();
    await Promise.all([node.publish('room', 'alice', sdp), node.publish('room', 'alice', sdp)]);
    expect((await room.router.dump()).transportIds).toHaveLength(1);
    node.removePeer('room', 'alice');
    expect((await room.router.dump()).transportIds).toHaveLength(0);
  });

  it.each(['create', 'connect', 'produce'])('discards delayed %s after the publisher changes rooms', async (stage) => {
    const node = await start();
    const { app, client } = signal(node);
    let release!: () => void;
    const gate = new Promise<void>((resolve) => {
      release = resolve;
    });
    let entered!: () => void;
    const started = new Promise<void>((resolve) => {
      entered = resolve;
    });
    async function delay<T>(value: T) {
      entered();
      await gate;
      return value;
    }
    try {
      const a = await client('alice'),
        b = await client('bob'),
        c = await client('carol');
      await a.join('old');
      await b.join('old');
      await c.join('new');
      const room = node['rooms'].get('old')!;
      const create = room.router.createWebRtcTransport.bind(room.router);
      vi.spyOn(room.router, 'createWebRtcTransport').mockImplementationOnce(async (opts) => {
        const t = await create(opts);
        if (stage === 'create') return delay(t);
        if (stage === 'connect') {
          const connect = t.connect.bind(t);
          vi.spyOn(t, 'connect').mockImplementationOnce(async (args) => delay(await connect(args)));
        } else {
          const produce = t.produce.bind(t);
          vi.spyOn(t, 'produce').mockImplementationOnce(async (args) => delay(await produce(args)));
        }
        return t;
      });
      const pending = expect(a.req('sfu.publish', { sdp: await audioOffer() })).rejects.toMatchObject({ code: 409 });
      await started;
      await a.req('room.leave', { room_id: 'old' });
      await a.join('new');
      release();
      await pending;
      expect((await room.router.dump()).transportIds).toHaveLength(0);
      expect(c.notify).not.toHaveBeenCalledWith('media.producer', expect.anything());
      expect(room.peers.get('bob')!['slots']).toHaveLength(0);
    } finally {
      release();
      app.close();
    }
  });

  it('keeps a same-UID replacement when old router creation rejects late', async () => {
    const node = await start();
    const { app, client } = signal(node);
    let fail!: () => void;
    const gate = new Promise<void>((resolve) => {
      fail = resolve;
    });
    try {
      const a = await client('alice');
      vi.spyOn(node['pool'].list()[0]!, 'createRouter').mockImplementationOnce(async () => {
        await gate;
        throw new Error('old router fault');
      });
      const old = expect(a.join('again')).rejects.toThrow('old router fault');
      await a.req('room.leave', { room_id: 'again' });
      await a.join('again');
      fail();
      await old;
      expect(app.sessions.ofUid('alice')?.roomId).toBe('again');
      expect(app.rooms.get('again')?.members.size).toBe(1);
      await a.req('sfu.publish', { sdp: await audioOffer() });
      expect(node['rooms'].get('again')?.peers.get('alice')?.micProducer).toBeDefined();
    } finally {
      fail();
      app.close();
    }
  });

  it('closes a live mic if the worker cannot confirm pause', async () => {
    const node = await start();
    await node.addPeer('room', 'alice', false);
    const sdp = await audioOffer();
    await node.publish('room', 'alice', sdp);
    const peer = node['rooms'].get('room')!.peers.get('alice')!;
    const mic = peer.micProducer!;
    expect(mic.paused).toBe(false);
    vi.spyOn(mic, 'pause').mockRejectedValueOnce(new Error('pause failed'));
    await expect(node.setMuted('room', 'alice', true)).rejects.toThrow('pause failed');
    expect(mic.closed).toBe(true);
    expect(peer.micProducer).toBeUndefined();
    await node.publish('room', 'alice', sdp);
    expect(peer.micProducer?.paused).toBe(true);
  });

  it('serializes initially unmuted publishers competing for one speaker slot', async () => {
    const node = await start();
    const { app, client } = signal(node);
    try {
      const a = await client('alice'),
        b = await client('bob');
      const join = { room_id: 'limit', policy: { max_speakers: 1 }, media: { audio: { muted: false } } };
      await a.req('room.join', join);
      await b.req('room.join', join);
      const [first, second] = await Promise.all([audioOffer(), audioOffer()]);
      const results = await Promise.allSettled([
        a.req('sfu.publish', { sdp: first }),
        b.req('sfu.publish', { sdp: second }),
      ]);
      expect(results[0]?.status).toBe('fulfilled');
      expect(results[1]).toMatchObject({ status: 'rejected', reason: { code: 429 } });
      expect(node.resumedAudioCount('limit')).toBe(1);
      await a.req('media.setMute', { source: 'mic', muted: true });
      await b.req('sfu.publish', { sdp: second });
      expect(node.resumedAudioCount('limit')).toBe(1);
    } finally {
      app.close();
    }
  });

  it('allows only one concurrent camera resume and keeps the rejected member paused', async () => {
    const node = await start();
    const { app, client } = signal(node);
    const pcs = [0, 1].map(() => new RTCPeerConnection({ iceServers: [], codecs: { video: [useH264()] } }));
    try {
      const clients = await Promise.all(['alice', 'bob'].map(client));
      for (const [i, c] of clients.entries()) {
        await c.req('room.join', { room_id: 'video', policy: { video: { enabled: true, max_publishers: 1 } } });
        const pc = pcs[i]!;
        pc.addTrack(new MediaStreamTrack({ kind: 'video' }));
        const { sdp } = await pc.createOffer();
        await c.req('sfu.publish', { sdp });
      }
      const results = await Promise.allSettled(
        clients.map((c) => c.req('media.setMute', { source: 'camera', muted: false })),
      );
      expect(results[0]?.status).toBe('fulfilled');
      expect(results[1]).toMatchObject({ status: 'rejected', reason: { code: 409 } });
      const room = node['rooms'].get('video')!;
      expect([...room.peers.values()].flatMap((peer) => [...peer.producers.values()].map((p) => p.paused))).toEqual([
        false,
        true,
      ]);
      expect(app.rooms.get('video')?.members.get('bob')?.video.camera).toBe(false);
    } finally {
      app.close();
      await Promise.all(pcs.map((pc) => pc.close()));
    }
  });

  it('keeps the published mic on rejected SDP and rolls back staged tracks on worker failure', async () => {
    const node = await start();
    await node.addPeer('room', 'alice', false, true);
    const sdp = await audioOffer();
    await node.publish('room', 'alice', sdp);
    const room = node['rooms'].get('room')!;
    const peer = room.peers.get('alice')!;
    const old = peer.micProducer!;
    await expect(node.publish('room', 'alice', sdp.replace('a=sendrecv', 'a=inactive'))).rejects.toMatchObject({
      code: 400,
    });
    await expect(node.publish('room', 'alice', sdp, [{ mid: '0', kind: 'audio', closed: true }])).rejects.toMatchObject(
      { code: 400 },
    );
    expect(old.closed).toBe(false);
    const pc = new RTCPeerConnection({ iceServers: [], codecs: { audio: [useOPUS()], video: [useH264()] } });
    try {
      pc.addTrack(new MediaStreamTrack({ kind: 'audio' }));
      pc.addTrack(new MediaStreamTrack({ kind: 'video' }));
      const next = (await pc.createOffer()).sdp;
      const send = peer['send']!;
      const produce = send.produce.bind(send);
      const spy = vi
        .spyOn(send, 'produce')
        .mockImplementationOnce((opts) => produce(opts))
        .mockRejectedValueOnce(Error('second track failed'));
      await expect(node.publish('room', 'alice', next)).rejects.toThrow('second track failed');
      expect(old.closed).toBe(false);
      expect((await send.dump()).producerIds).toEqual([old.id]);
      spy.mockRestore();
      await node.publish('room', 'alice', next);
      expect(old.closed).toBe(true);
      expect(peer.producers.size).toBe(2);
    } finally {
      await pc.close();
    }
  });

  it.each(['leave', 'error'])('continues host mute after a target %s', async (scenario) => {
    const node = await start();
    const { app, client } = signal(node);
    try {
      const a = await client('alice'),
        b = await client('bob'),
        c = await client('carol');
      for (const member of [a, b, c])
        await member.req('room.join', { room_id: 'room', media: { audio: { muted: false } } });
      const mute = node.setMuted.bind(node);
      vi.spyOn(node, 'setMuted').mockImplementation(async (room, uid, muted, source) => {
        if (scenario === 'leave' && uid === 'alice') await b.req('room.leave', { room_id: 'room' });
        if (scenario === 'error' && uid === 'bob') throw Error('pause fault');
        return mute(room, uid, muted, source);
      });
      const result = await a.req('host.muteAll', {});
      expect(result).toEqual(
        scenario === 'error' ? { muted: ['alice', 'carol'], failed: ['bob'] } : { muted: ['alice', 'carol'] },
      );
      expect(app.rooms.get('room')!.members.get('carol')!.audio.muted).toBe(true);
      expect(c.notify).toHaveBeenCalledWith('media.forceMute', expect.anything());
    } finally {
      app.close();
    }
  });
});
