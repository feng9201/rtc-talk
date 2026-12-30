import { EventEmitter } from 'node:events';
import type { types as ms } from 'mediasoup';
import { pino } from 'pino';
import { afterEach, describe, expect, it, vi } from 'vitest';
import { PeerMedia } from '../src/media/room-media.js';

function deferred<T>() {
  let resolve!: (value: T) => void;
  let reject!: (error: Error) => void;
  const promise = new Promise<T>((yes, no) => {
    resolve = yes;
    reject = no;
  });
  return { promise, resolve, reject };
}
function consumer() {
  const value = Object.assign(new EventEmitter(), {
    closed: false,
    close: vi.fn(() => {
      value.closed = true;
    }),
  });
  return value as unknown as ms.Consumer;
}
function producer(id: string, source = 'camera') {
  return { id, kind: 'video', closed: false, appData: { source } } as unknown as ms.Producer;
}

describe('consumer MID reservations', () => {
  let peer: PeerMedia;
  afterEach(() => peer?.close());
  function fixture(delayedRecv = false) {
    const calls: { mid: string; result: ReturnType<typeof deferred<ms.Consumer>> }[] = [];
    const transport = {
      close: vi.fn(),
      consume: vi.fn(({ mid }: { mid: string }) => {
        const result = deferred<ms.Consumer>();
        calls.push({ mid, result });
        return result.promise;
      }),
    };
    const opening = deferred<ms.WebRtcTransport>();
    const router = {
      rtpCapabilities: {},
      createWebRtcTransport: vi.fn(() => (delayedRecv ? opening.promise : Promise.resolve(transport))),
    };
    peer = new PeerMedia(
      'receiver',
      router as unknown as ms.Router,
      {} as ms.WebRtcServer,
      pino({ enabled: false }),
      async () => {
        throw new Error('not negotiating');
      },
      true,
    );
    // Exercise the actual production method; control only asynchronous transport IO.
    const state = peer as unknown as {
      openConsumer(p: ms.Producer, uid: string): Promise<void>;
      slots: { mid: string; closed: boolean; consumer?: ms.Consumer; producerId?: string }[];
    };
    return { state, calls, transport, opening };
  }
  it('reuses an old MID once while concurrent camera/screen both survive', async () => {
    const { state, calls } = fixture();
    const first = state.openConsumer(producer('old'), 'sender');
    await vi.waitFor(() => expect(calls).toHaveLength(1));
    calls[0]!.result.resolve(consumer());
    await first;
    peer.unsubscribe('old');
    const camera = state.openConsumer(producer('camera'), 'sender');
    const screen = state.openConsumer(producer('screen', 'screen'), 'sender');
    await vi.waitFor(() => expect(calls).toHaveLength(3));
    expect(calls[1]!.mid).not.toBe(calls[2]!.mid);
    calls[2]!.result.resolve(consumer());
    calls[1]!.result.resolve(consumer());
    await Promise.all([camera, screen]);
    expect(
      state.slots
        .filter((s) => !s.closed && s.consumer)
        .map((s) => s.producerId)
        .sort(),
    ).toEqual(['camera', 'screen']);
  });
  it('deduplicates before receive transport creation completes', async () => {
    const { state, calls, opening, transport } = fixture(true);
    const p = producer('one');
    const a = state.openConsumer(p, 'sender');
    const b = state.openConsumer(p, 'sender');
    opening.resolve(transport as unknown as ms.WebRtcTransport);
    await vi.waitFor(() => expect(calls).toHaveLength(1));
    calls[0]!.result.resolve(consumer());
    await Promise.all([a, b]);
  });
  it('releases a failed reservation so the same producer can retry', async () => {
    const { state, calls } = fixture();
    const p = producer('one');
    const a = state.openConsumer(p, 'sender');
    const rejected = expect(a).rejects.toThrow('consume failed');
    await vi.waitFor(() => expect(calls).toHaveLength(1));
    calls[0]!.result.reject(new Error('consume failed'));
    await rejected;
    const b = state.openConsumer(p, 'sender');
    await vi.waitFor(() => expect(calls).toHaveLength(2));
    expect(calls[1]!.mid).toBe(calls[0]!.mid);
    calls[1]!.result.resolve(consumer());
    await b;
    expect(state.slots.filter((s) => !s.closed)).toHaveLength(1);
  });
  for (const action of ['peer-close', 'producer-close', 'unsubscribe']) {
    it(`discards a late consumer after ${action}`, async () => {
      const { state, calls } = fixture();
      const p = producer('one');
      const a = state.openConsumer(p, 'sender');
      await vi.waitFor(() => expect(calls).toHaveLength(1));
      if (action === 'peer-close') peer.close();
      else if (action === 'producer-close') Object.assign(p, { closed: true });
      else peer.unsubscribe(p.id);
      const late = consumer();
      calls[0]!.result.resolve(late);
      await a;
      expect(late.close).toHaveBeenCalled();
      expect(state.slots.filter((s) => !s.closed)).toHaveLength(0);
    });
  }
  it('does not release a replacement reservation when the old result arrives', async () => {
    const { state, calls } = fixture();
    const p = producer('one');
    const a = state.openConsumer(p, 'sender');
    await vi.waitFor(() => expect(calls).toHaveLength(1));
    peer.unsubscribe(p.id);
    const b = state.openConsumer(p, 'sender');
    await vi.waitFor(() => expect(calls).toHaveLength(2));
    const fresh = consumer();
    calls[1]!.result.resolve(fresh);
    await b;
    const stale = consumer();
    calls[0]!.result.resolve(stale);
    await a;
    expect(stale.closed).toBe(true);
    expect(fresh.closed).toBe(false);
    expect(state.slots.filter((s) => !s.closed && s.consumer === fresh)).toHaveLength(1);
  });
  it('cancels a subscription before receive transport is ready', async () => {
    const { state, calls, opening, transport } = fixture(true);
    const p = producer('one');
    const a = state.openConsumer(p, 'sender');
    peer.unsubscribe(p.id);
    opening.resolve(transport as unknown as ms.WebRtcTransport);
    await a;
    expect(calls).toHaveLength(0);
  });

  it.each(['exhaust', 'close', 'recover'])('bounds quiet receiver retries on %s', async (scenario) => {
    vi.useFakeTimers();
    try {
      fixture();
      let attempts = 0;
      const negotiate = vi
        .spyOn(peer as unknown as { negotiateOnce(): Promise<void> }, 'negotiateOnce')
        .mockImplementation(async () => {
          attempts++;
          if (scenario !== 'recover' || attempts === 1) throw new Error('answer timeout');
        });
      peer['schedule']();
      await vi.advanceTimersByTimeAsync(150);
      if (scenario === 'close') peer.close();
      await vi.advanceTimersByTimeAsync(10000);
      expect(negotiate).toHaveBeenCalledTimes(scenario === 'close' ? 1 : scenario === 'recover' ? 2 : 4);
    } finally {
      vi.useRealTimers();
    }
  });
});
