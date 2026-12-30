import * as mediasoup from 'mediasoup';
import type { types as ms } from 'mediasoup';
import { TalkError } from '../gateway/protocol.js';
import type { Logger } from '../logger.js';
import { MEDIA_CODECS } from './codecs.js';
import { RoomMedia, type AnswerHandler, type ProducerState } from './room-media.js';
import { WorkerPool } from './worker-pool.js';

export interface MediaNodeOptions {
  numWorkers: number;
  workerBin: string | undefined;
  listenIp: string;
  announcedAddress: string | undefined;
  port: number;
  logger: Logger;
  onWorkerDied: (err: Error) => void;
}

function peerKey(roomId: string, uid: string): string {
  return `${roomId}\0${uid}`;
}

export class MediaNode {
  private readonly rooms = new Map<string, RoomMedia>();
  // 同名房间重建和同 UID 重入时，旧任务不能提交或清理新实例。
  private readonly opening = new Map<string, { generation: symbol; task: Promise<RoomMedia | undefined> }>();
  private readonly joining = new Map<string, symbol>();
  private shuttingDown = false;
  private readonly servers: ms.WebRtcServer[] = [];
  private answer: AnswerHandler = () => Promise.reject(new TalkError(500, 'no answer handler'));
  /** 主讲人 / 音量回调，由信令层注入；没有订阅者时仍然产生事件，由上层过滤 */
  private audioSink: {
    activeSpeaker?: (roomId: string, uid: string) => void;
    audioLevels?: (roomId: string, entries: { uid: string; level: number }[]) => void;
  } = {};

  private constructor(
    private readonly pool: WorkerPool,
    private readonly log: Logger,
  ) {}

  static async create(opts: MediaNodeOptions): Promise<MediaNode> {
    const pool = await WorkerPool.create({
      numWorkers: opts.numWorkers,
      workerBin: opts.workerBin,
      logger: opts.logger,
      onWorkerDied: opts.onWorkerDied,
    });
    const node = new MediaNode(pool, opts.logger.child({ mod: 'media' }));
    const announced = opts.announcedAddress;
    for (const [i, worker] of pool.list().entries()) {
      const port = opts.port + i;
      const server = await worker.createWebRtcServer({
        listenInfos: [
          { protocol: 'udp', ip: opts.listenIp, port, ...(announced ? { announcedAddress: announced } : {}) },
          { protocol: 'tcp', ip: opts.listenIp, port, ...(announced ? { announcedAddress: announced } : {}) },
        ],
      });
      node.servers.push(server);
      node.log.info({ port, announced, pid: worker.pid }, 'webrtc server listening');
    }
    return node;
  }

  /** 由信令层注入：把 sfu.offer 发给客户端并拿到 answer SDP */
  setAnswerHandler(handler: AnswerHandler): void {
    this.answer = handler;
  }

  /** 由信令层注入：主讲人与音量事件（仅 SFU，房间创建时懒加载 observer） */
  setAudioObservers(sink: {
    activeSpeaker?: (roomId: string, uid: string) => void;
    audioLevels?: (roomId: string, entries: { uid: string; level: number }[]) => void;
  }): void {
    this.audioSink = sink;
  }

  private serverFor(worker: ms.Worker): ms.WebRtcServer {
    const idx = this.pool.list().indexOf(worker);
    const server = this.servers[idx];
    if (!server) throw new Error('webrtc server missing for worker');
    return server;
  }

  async addPeer(roomId: string, uid: string, muted: boolean, videoOn = false): Promise<void> {
    const key = peerKey(roomId, uid);
    const ticket = Symbol(key);
    this.joining.set(key, ticket);
    try {
      const room = await this.openRoom(roomId);
      if (this.joining.get(key) !== ticket) return;
      if (!room || this.rooms.get(roomId) !== room) throw new TalkError(409, 'media room closed');
      room.addPeer(uid, muted, videoOn);
    } finally {
      if (this.joining.get(key) === ticket) this.joining.delete(key);
    }
  }

  private openRoom(roomId: string): Promise<RoomMedia | undefined> {
    if (this.shuttingDown) return Promise.reject(new TalkError(409, 'media node closed'));
    const existing = this.rooms.get(roomId);
    if (existing) return Promise.resolve(existing);
    const pending = this.opening.get(roomId);
    if (pending) return pending.task;
    const generation = Symbol(roomId);
    const task = this.createRoom(roomId, generation).finally(() => {
      if (this.opening.get(roomId)?.generation === generation) this.opening.delete(roomId);
    });
    this.opening.set(roomId, { generation, task });
    return task;
  }

  private async createRoom(roomId: string, generation: symbol): Promise<RoomMedia | undefined> {
    const worker = this.pool.pick();
    const router = await worker.createRouter({ mediaCodecs: MEDIA_CODECS });
    if (this.opening.get(roomId)?.generation !== generation || this.shuttingDown) {
      router.close();
      this.log.info({ room: roomId, router: router.id }, 'router discarded');
      return undefined;
    }
    const current = this.rooms.get(roomId);
    if (current) {
      router.close();
      this.log.warn({ room: roomId, router: router.id, kept: current.router.id }, 'duplicate router discarded');
      return current;
    }
    const room = new RoomMedia(roomId, router, this.serverFor(worker), this.log, this.answer);
    room.onActiveSpeaker = (uid) => this.audioSink.activeSpeaker?.(roomId, uid);
    room.onAudioLevels = (entries) => this.audioSink.audioLevels?.(roomId, entries);
    this.rooms.set(roomId, room);
    void room
      .enableObservers()
      .catch((err: unknown) => this.log.warn({ err, room: roomId }, 'enable audio observers failed'));
    this.log.info({ room: roomId, router: router.id }, 'router created');
    return room;
  }

  removePeer(roomId: string, uid: string): void {
    this.joining.delete(peerKey(roomId, uid));
    this.rooms.get(roomId)?.removePeer(uid);
  }

  closeRoom(roomId: string): void {
    this.opening.delete(roomId);
    const room = this.rooms.get(roomId);
    if (!room) return;
    const routerId = room.router.id;
    room.close();
    this.rooms.delete(roomId);
    this.log.info({ room: roomId, router: routerId }, 'router closed');
  }

  async publish(
    roomId: string,
    uid: string,
    sdp: string,
    tracks?: { mid: string; kind: 'audio' | 'video'; source?: 'mic' | 'camera' | 'screen'; closed?: boolean }[],
    video?: { enabled: boolean; max_publishers: number },
    checkMic?: () => void,
  ) {
    const room = this.rooms.get(roomId);
    const peer = room?.peers.get(uid);
    if (!room || !peer) throw new TalkError(409, 'not in room');
    /** 房间内活跃（未关闭且未暂停）的视频 producer 数；本端被本次 offer 原位替换的 mid 不计（重发布/ICE restart） */
    const countRoomVideo = (excludeMids: Set<string>): number => {
      let count = 0;
      for (const other of room.peers.values()) {
        for (const p of other.producers.values()) {
          if (p.closed || p.paused || p.kind !== 'video') continue;
          if (other === peer && excludeMids.has(String(p.appData.mid))) continue;
          count++;
        }
      }
      return count;
    };
    const result = await peer.publish(sdp, tracks, video, countRoomVideo, checkMic);
    if (this.rooms.get(roomId) !== room || room.peers.get(uid) !== peer) {
      throw new TalkError(409, 'publisher left');
    }
    for (const producer of peer.producers.values()) {
      for (const other of room.peers.values()) other.subscribe(producer, uid);
    }
    return result;
  }

  checkVideoResume(
    roomId: string,
    uid: string,
    source: 'camera' | 'screen',
    policy: { enabled: boolean; max_publishers: number },
  ): void {
    if (!policy.enabled) throw new TalkError(409, 'video disabled by room policy');
    const room = this.rooms.get(roomId);
    if (!room) return;
    let active = 0;
    let matches = 0;
    for (const peer of room.peers.values()) {
      for (const p of peer.producers.values()) {
        if (p.closed || p.kind !== 'video') continue;
        const target = peer.uid === uid && p.appData.source === source;
        if (target) matches++;
        if (target || !p.paused) active++;
      }
    }
    if (matches > 1) throw new TalkError(409, 'duplicate video source');
    if (active > policy.max_publishers || (!matches && active >= policy.max_publishers))
      throw new TalkError(409, 'video publisher limit reached');
  }

  async setMuted(
    roomId: string,
    uid: string,
    muted: boolean,
    source: 'mic' | 'camera' | 'screen' = 'mic',
  ): Promise<ProducerState[]> {
    const peer = this.rooms.get(roomId)?.peers.get(uid);
    if (!peer) {
      this.log.warn({ room: roomId, uid, source }, 'setMuted: peer not in media room');
      return [];
    }
    return peer.setMuted(source, muted);
  }

  async restartIce(roomId: string, uid: string, pc: 'send' | 'recv'): Promise<void> {
    const peer = this.rooms.get(roomId)?.peers.get(uid);
    if (!peer) throw new TalkError(409, 'not in room');
    await peer.restartIce(pc);
  }

  /** 房间内处于 resume 的音频 producer 数（free 模式的 max_speakers 用） */
  resumedAudioCount(roomId: string, excludeUid?: string): number {
    const room = this.rooms.get(roomId);
    if (!room) return 0;
    let count = 0;
    for (const [uid, peer] of room.peers) {
      if (uid === excludeUid) continue;
      for (const p of peer.producers.values()) {
        if (!p.closed && !p.paused && p.kind === 'audio') count++;
      }
    }
    return count;
  }

  onPeerOnline(roomId: string, uid: string): void {
    const peer = this.rooms.get(roomId)?.peers.get(uid);
    if (!peer?.needsFlush) return;
    peer.needsFlush = false;
    peer.flush();
  }

  status() {
    return { workers: this.pool.status(), rooms: this.rooms.size, version: mediasoup.version };
  }

  close(): void {
    this.shuttingDown = true;
    this.opening.clear();
    this.joining.clear();
    for (const room of this.rooms.values()) room.close();
    this.rooms.clear();
    for (const s of this.servers) s.close();
    this.pool.close();
  }
}
