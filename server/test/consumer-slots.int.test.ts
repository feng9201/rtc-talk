import * as mediasoup from 'mediasoup';
import type { types as ms } from 'mediasoup';
import { pino } from 'pino';
import { expect, it } from 'vitest';
import { MEDIA_CODECS } from '../src/media/codecs.js';
import { PeerMedia, type RecvOffer } from '../src/media/room-media.js';

it('keeps concurrent rejoin camera and screen in the actual mediasoup subscription offer', async () => {
  const worker = await mediasoup.createWorker({ workerBin: process.env.MEDIASOUP_WORKER_BIN });
  let peer: PeerMedia | undefined;
  try {
    const router = await worker.createRouter({ mediaCodecs: MEDIA_CODECS });
    const server = await worker.createWebRtcServer({ listenInfos: [{ protocol: 'udp', ip: '127.0.0.1', port: 0 }] });
    const publisher = await router.createDirectTransport();
    const makeProducer = (ssrc: number, source: string) =>
      publisher.produce({
        kind: 'video',
        appData: { source },
        rtpParameters: {
          codecs: [
            {
              mimeType: 'video/H264',
              payloadType: 102,
              clockRate: 90000,
              parameters: { 'packetization-mode': 1, 'profile-level-id': '42e01f', 'level-asymmetry-allowed': 1 },
            },
          ],
          encodings: [{ ssrc }],
        },
      });
    const offers: RecvOffer[] = [];
    peer = new PeerMedia(
      'receiver',
      router,
      server,
      pino({ enabled: false }),
      async (_uid, offer) => {
        offers.push(offer);
        throw new Error('offer captured; no browser DTLS in this test');
      },
      true,
    );
    const state = peer as unknown as { openConsumer(producer: ms.Producer, uid: string): Promise<void> };
    const old = await makeProducer(1001, 'camera');
    await state.openConsumer(old, 'sender');
    peer.unsubscribe(old.id);
    old.close();
    const camera = await makeProducer(1002, 'camera');
    const screen = await makeProducer(1003, 'screen');
    await Promise.all([state.openConsumer(camera, 'sender'), state.openConsumer(screen, 'sender')]);
    await expect.poll(() => offers.some((o) => o.consumers.length === 2)).toBe(true);
    const offer = offers.find((o) => o.consumers.length === 2)!;
    expect(new Set(offer.consumers.map((c) => c.mid)).size).toBe(2);
    expect(offer.consumers.map((c) => c.source).sort()).toEqual(['camera', 'screen']);
    expect(new Set(offer.consumers.map((c) => c.producer_id))).toEqual(new Set([camera.id, screen.id]));
    expect(offer.closed).toHaveLength(0);
  } finally {
    peer?.close();
    worker.close();
  }
});
