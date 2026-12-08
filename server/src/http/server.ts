import { createServer, request, type IncomingHttpHeaders, type IncomingMessage, type Server, type ServerResponse } from 'node:http';
import { pipeline } from 'node:stream';
import type { Logger } from '../logger.js';
import { TalkError } from '../gateway/protocol.js';

const downloadPath = '/cloudflared-fips-linux-amd64';

export interface HealthInfo {
  ok: boolean;
  [key: string]: unknown;
}

export interface RouteResult {
  status: number;
  body: unknown;
  /** 不传按 JSON；/metrics 用 text/plain */
  contentType?: string;
}

/** GET 路由；抛 TalkError 时按其 code 返回 */
export type Route = (url: URL, req: IncomingMessage) => RouteResult | Promise<RouteResult>;

export interface HttpServerOptions {
  logger: Logger;
  health: () => HealthInfo;
  routes?: Record<string, Route>;
}

function sendBody(
  res: ServerResponse,
  status: number,
  body: unknown,
  contentType = 'application/json; charset=utf-8',
): void {
  const data = typeof body === 'string' ? body : JSON.stringify(body);
  res.writeHead(status, {
    'content-type': contentType,
    'content-length': Buffer.byteLength(data),
    'cache-control': 'no-store',
  });
  res.end(data);
}

function proxyDownload(req: IncomingMessage, res: ServerResponse): void {
  const headers: IncomingHttpHeaders = {};
  for (const name of ['range', 'if-range', 'if-match', 'if-none-match', 'if-modified-since', 'if-unmodified-since']) {
    const value = req.headers[name];
    if (value !== undefined) headers[name] = value;
  }

  const upstream = request({
    hostname: '127.0.0.1',
    port: 8090,
    path: downloadPath,
    method: req.method,
    headers,
  }, (response) => {
    delete response.headers.connection;
    delete response.headers['keep-alive'];
    delete response.headers['transfer-encoding'];
    res.writeHead(response.statusCode ?? 502, response.headers);
    pipeline(response, res, () => {});
  });
  upstream.setTimeout(15_000, () => upstream.destroy());
  upstream.on('error', () => {
    if (!res.destroyed && !res.headersSent) sendBody(res, 502, { error: 'download_unavailable' });
  });
  res.once('close', () => {
    if (!res.writableFinished) upstream.destroy();
  });
  upstream.end();
}

export function createHttpServer(opts: HttpServerOptions): Server {
  const downloadEnabled = process.env.TALK_CLOUDFLARED_DOWNLOAD === '1';
  const routes: Record<string, Route> = {
    ...opts.routes,
    '/healthz': () => {
      const info = opts.health();
      return { status: info.ok ? 200 : 503, body: info };
    },
  };
  return createServer((req: IncomingMessage, res: ServerResponse) => {
    const url = new URL(req.url ?? '/', 'http://localhost');
    if (downloadEnabled && url.pathname === downloadPath && (req.method === 'GET' || req.method === 'HEAD')) {
      proxyDownload(req, res);
      return;
    }
    const route = req.method === 'GET' ? routes[url.pathname] : undefined;
    if (!route) {
      sendBody(res, 404, { error: 'not_found' });
      return;
    }
    Promise.resolve()
      .then(() => route(url, req))
      .then(
        (r) => sendBody(res, r.status, r.body, r.contentType),
        (err: unknown) => {
          if (err instanceof TalkError) {
            sendBody(res, err.code, { error: err.reason, msg: err.message });
          } else {
            opts.logger.error({ err, path: url.pathname }, 'http route failed');
            sendBody(res, 500, { error: 'internal' });
          }
        },
      );
  });
}

export function listen(server: Server, host: string, port: number): Promise<void> {
  return new Promise((resolve, reject) => {
    server.once('error', reject);
    server.listen(port, host, () => {
      server.off('error', reject);
      resolve();
    });
  });
}
