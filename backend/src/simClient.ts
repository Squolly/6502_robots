import net from "node:net";

export interface SimClientOptions {
  host: string;
  port: number;
}

export class SimClient {
  constructor(private readonly opts: SimClientOptions) {}

  send<T = unknown>(payload: object): Promise<T> {
    return new Promise((resolve, reject) => {
      const socket = net.createConnection(this.opts.port, this.opts.host);
      let response = "";

      socket.on("connect", () => {
        socket.write(`${JSON.stringify(payload)}\n`);
      });

      socket.on("data", (chunk: Buffer) => {
        response += chunk.toString("utf8");
        if (response.includes("\n")) {
          socket.end();
        }
      });

      socket.on("end", () => {
        const line = response.trim();
        if (!line) {
          reject(new Error("empty response from simulation"));
          return;
        }
        try {
          resolve(JSON.parse(line) as T);
        } catch (error) {
          reject(new Error(`invalid simulation response: ${String(error)}`));
        }
      });

      socket.on("error", (err) => {
        reject(err);
      });
    });
  }
}
