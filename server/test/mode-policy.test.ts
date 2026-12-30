import { RoomMode } from '../src/call/room-mode.js';
import { RoomManager } from '../src/room/room-manager.js';
import { pino } from 'pino';
import { describe, expect, it, vi } from 'vitest';
import { desiredMediaMode } from '../src/call/mode-policy.js';

describe('desiredMediaMode', () => {
  const base = { policy: 'auto' as const, memberCount: 2, allSupportP2p: true, stickySfu: false };

  it('uses p2p only for two peers that both support it', () => {
    expect(desiredMediaMode(base)).toBe('p2p');
    expect(desiredMediaMode({ ...base, policy: 'p2p' })).toBe('p2p');
    expect(desiredMediaMode({ ...base, memberCount: 1 })).toBe('sfu');
    expect(desiredMediaMode({ ...base, memberCount: 3 })).toBe('sfu');
    expect(desiredMediaMode({ ...base, allSupportP2p: false })).toBe('sfu');
  });

  it('stays on sfu when policy says so or the room already migrated', () => {
    expect(desiredMediaMode({ ...base, policy: 'sfu' })).toBe('sfu');
    expect(desiredMediaMode({ ...base, stickySfu: true })).toBe('sfu');
  });

  it('forces sfu for ptt and moderated rooms', () => {
    expect(desiredMediaMode({ ...base, talkMode: 'ptt' })).toBe('sfu');
    expect(desiredMediaMode({ ...base, talkMode: 'moderated' })).toBe('sfu');
    expect(desiredMediaMode({ ...base, talkMode: 'free' })).toBe('p2p');
  });
});

it.each(['retry', 'exhaust', 'leave', 'resume', 'split', 'close'])(
  'settles partial SFU confirmations on %s',
  async (scenario) => {
    vi.useFakeTimers();
    const rooms = new RoomManager({ maxPeersLimit: 20, onEvent: () => {} });
    const join = (uid: string) => rooms.join({ roomId: 'r', uid, display: uid, muted: true, platform: 'linux' });
    const calls: string[] = [],
      closed: string[] = [];
    let offline = false;
    const mode = new RoomMode({
      logger: pino({ enabled: false }),
      room: (id) => rooms.get(id),
      p2pTimeoutMs: 10000,
      callerOf: () => undefined,
      online: (uid) => uid !== 'b' || !offline,
      supportsP2p: () => true,
      supportsP2pVideo: () => true,
      request: async (uid, _, payload) => {
        if ((payload as { mode: string }).mode !== 'sfu') return;
        calls.push(uid);
        if (scenario === 'split' && uid === 'a') throw Error('offline partner');
        if (
          uid === 'b' &&
          (scenario === 'exhaust' || (scenario !== 'resume' && calls.filter((id) => id === 'b').length === 1))
        )
          throw Error('no ack');
      },
      notify: (uid, event) => {
        if (event === 'p2p.close') closed.push(uid);
      },
    });
    try {
      join('a');
      join('b');
      expect((await mode.sync('r', 'a')).media_mode).toBe('p2p');
      offline = scenario === 'resume' || scenario === 'split';
      join('c');
      await mode.sync('r', 'c');
      await vi.advanceTimersByTimeAsync(1);
      expect(closed).toEqual([]);
      if (scenario === 'split') {
        await vi.advanceTimersByTimeAsync(5000);
        expect(closed).toEqual([]);
      }
      if (scenario === 'leave') rooms.leave('r', 'b', 'leave');
      if (scenario === 'close') mode.onRoomClosed('r');
      else {
        offline = false;
        await mode.sync('r');
      }
      await vi.advanceTimersByTimeAsync(5000);
      expect(calls.filter((uid) => uid === 'a')).toHaveLength(scenario === 'split' ? 3 : 1);
      expect(calls.filter((uid) => uid === 'b')).toHaveLength(
        scenario === 'exhaust' ? 3 : scenario === 'retry' || scenario === 'split' ? 2 : 1,
      );
      expect(closed).toEqual(scenario === 'close' ? [] : scenario === 'leave' ? ['a'] : ['a', 'b']);
      expect(mode.current('r')).toBe('sfu');
    } finally {
      mode.close();
      vi.useRealTimers();
    }
  },
);
