/** 每个房间实例独立排队。失败只传回调用者，不阻塞队尾。 */
export class Serial {
  private tail?: Promise<void>;

  run<T>(operation: () => Promise<T>): Promise<T> {
    const result = this.tail ? this.tail.then(operation) : operation();
    const done = () => {
      if (this.tail === tail) this.tail = undefined;
    };
    const tail = result.then(done, done);
    this.tail = tail;
    return result;
  }
}
