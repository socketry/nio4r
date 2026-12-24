# frozen_string_literal: true

# Released under the MIT License.
# Copyright, 2011-2017, by Tony Arcieri.
# Copyright, 2012, by Logan Bowers.
# Copyright, 2013, by Ravil Bayramgalin.
# Copyright, 2013, by Tim Carey-Smith.
# Copyright, 2015, by Vladimir Kochnev.
# Copyright, 2016, by Tiago Cardoso.
# Copyright, 2019-2023, by Samuel Williams.
# Copyright, 2019, by Jesús Burgos Maciá.
# Copyright, 2020, by Thomas Dziedzic.
# Copyright, 2021, by Joao Fernandes.

require "spec_helper"
require "timeout"

RSpec.describe NIO::Selector do
  let(:pair)   { IO.pipe }
  let(:reader) { pair.first }
  let(:writer) { pair.last }

  context ".backends" do
    it "knows all supported backends" do
      expect(described_class.backends).to be_a Array
      expect(described_class.backends.first).to be_a Symbol
    end
  end

  context "#initialize" do
    it "allows explicitly specifying a backend" do |example|
      backend = described_class.backends.first
      selector = described_class.new(backend)
      expect(selector.backend).to eq backend

      example.reporter.message "Supported backends: #{described_class.backends}"
    end

    it "automatically selects a backend if none or nil is specified" do
      expect(described_class.new.backend).to eq described_class.new(nil).backend
    end

    it "raises ArgumentError if given an invalid backend" do
      expect { described_class.new(:derp) }.to raise_error ArgumentError
    end

    it "raises TypeError if given a non-Symbol parameter" do
      expect { described_class.new(42).to raise_error TypeError }
    end
  end

  context "backend" do
    it "knows its backend" do |example|
      expect(subject.backend).to be_a Symbol

      example.reporter.message "Current backend: #{subject.backend}"
    end
  end

  context "register" do
    it "registers IO objects" do
      monitor = subject.register(reader, :r)
      expect(monitor).not_to be_closed
    end

    it "raises TypeError if asked to register non-IO objects" do
      expect { subject.register(42, :r) }.to raise_exception TypeError
    end

    it "raises when asked to register after closing" do
      subject.close
      expect { subject.register(reader, :r) }.to raise_exception IOError
    end
  end

  it "knows which IO objects are registered" do
    subject.register(reader, :r)
    expect(subject).to be_registered(reader)
    expect(subject).not_to be_registered(writer)
  end

  it "deregisters IO objects" do
    subject.register(reader, :r)

    monitor = subject.deregister(reader)
    expect(subject).not_to be_registered(reader)
    expect(monitor).to be_closed
  end

  it "allows deregistering closed IO objects" do
    subject.register(reader, :r)
    reader.close

    expect do
      subject.deregister(reader)
    end.not_to raise_error
  end

  it "reports if it is empty" do
    expect(subject).to be_empty
    subject.register(reader, :r)
    expect(subject).not_to be_empty
  end

  # This spec might seem a bit silly, but this actually something the
  # Java NIO API specifically precludes that we need to work around
  it "allows reregistration of the same IO object across select calls" do
    monitor = subject.register(reader, :r)
    writer << "ohai"

    expect(subject.select).to include monitor
    expect(reader.read(4)).to eq("ohai")
    subject.deregister(reader)

    new_monitor = subject.register(reader, :r)
    writer << "thar"
    expect(subject.select).to include new_monitor
    expect(reader.read(4)).to eq("thar")
  end

  context "timeouts" do
    let(:select_precision) {0.2}
    let(:timeout) {2.0}
    let(:payload) {"hi there"}

    it "waits for timeout when selecting from empty selector" do
      started_at = Time.now
      expect(subject.select(timeout)).to be_nil
      expect(Time.now - started_at).to be_within(select_precision).of(timeout)
    end

    it "waits for a timeout when selecting with reader" do
      monitor = subject.register(reader, :r)

      writer << payload

      started_at = Time.now
      expect(subject.select(timeout)).to include monitor
      expect(Time.now - started_at).to be_within(select_precision).of(0)
      reader.read_nonblock(payload.size)

      started_at = Time.now
      expect(subject.select(timeout)).to be_nil
      expect(Time.now - started_at).to be_within(select_precision).of(timeout)
    end

    it "waits instead of returning immediately for sub-millisecond timeouts" do
      subject.register(reader, :r)

      sub_ms_timeout = 0.0005
      iterations = 20
      started_at = Process.clock_gettime(Process::CLOCK_MONOTONIC)
      iterations.times do
        expect(subject.select(sub_ms_timeout)).to be_nil
      end
      elapsed = Process.clock_gettime(Process::CLOCK_MONOTONIC) - started_at

      expect(elapsed).to be >= (sub_ms_timeout * iterations) / 2
    end

    it "raises ArgumentError if given a negative timeout" do
      subject.register(reader, :r)

      expect do
        subject.select(-1)
      end.to raise_exception(ArgumentError)
    end
  end

  context "wakeup" do
    let(:select_precision) {0.2}

    it "wakes up if signaled to from another thread" do
      subject.register(reader, :r)

      thread = Thread.new do
        started_at = Time.now
        expect(subject.select).to eq []
        Time.now - started_at
      end

      timeout = 0.1
      sleep timeout
      subject.wakeup

      expect(thread.value).to be_within(select_precision).of(timeout)
    end

    it "raises IOError if asked to wake up a closed selector" do
      subject.close
      expect(subject).to be_closed

      expect { subject.wakeup }.to raise_exception IOError
    end

    it "coalesces repeated wakeups before select", unless: NIO.engine == "java" do
      subject.register(reader, :r)

      100.times { subject.wakeup }
      expect(subject.select(1)).to eq []
      expect(subject.select(0)).to be_nil
    end

    it "can be woken up after a forked process handles a wakeup", if: Process.respond_to?(:fork) do
      # The event queue used by the kqueue backend isn't inherited by child processes
      selector = NIO.engine == "libev" ? described_class.new(:poll) : subject
      selector.wakeup

      Process.wait(fork { selector.select(0) && exit!(true) })
      thread = Thread.new { selector.select }
      Thread.pass until thread.status == "sleep"
      selector.wakeup

      expect(thread.join(2)).to be_truthy
    ensure
      thread&.kill&.join
      selector&.close
    end

    it "coalesces concurrent wakeups across threads without losing wakeups" do
      subject.register(reader, :r)

      Timeout.timeout(5) do
        20.times do
          ready = Queue.new
          select_thread = Thread.new do
            ready << true
            subject.select
          end

          ready.pop
          Thread.pass until select_thread.status == "sleep" || !select_thread.alive?

          wakers = Array.new(4) do
            Thread.new { 50.times { subject.wakeup } }
          end

          expect(select_thread.value).to eq []
          wakers.each(&:join)

          # Drain any wakeup signaled after select returned
          subject.select(0)
        end
      end

      expect(subject.select(0)).to be_nil
    end
  end

  context "select" do
    it "does not block on super small precision intervals" do
      wait_interval = 1e-4

      expect do
        Timeout.timeout(2) do
          subject.select(wait_interval)
        end
      end.not_to raise_error
    end

    it "selects IO objects" do
      writer << "ohai"
      unready = IO.pipe.first

      reader_monitor  = subject.register(reader, :r)
      unready_monitor = subject.register(unready, :r)

      selected = subject.select(0)
      expect(selected.size).to eq(1)
      expect(selected).to include reader_monitor
      expect(selected).not_to include unready_monitor
    end

    it "selects closed IO objects" do
      monitor = subject.register(reader, :r)
      expect(subject.select(0)).to be_nil

      thread = Thread.new { subject.select }
      Thread.pass while thread.status && thread.status != "sleep"

      writer.close
      selected = thread.value
      expect(selected).to include monitor
    end

    it "iterates across selected objects with a block" do
      readable1, writer = IO.pipe
      writer << "ohai"

      readable2, writer = IO.pipe
      writer << "ohai"

      # Keep the writer, as the reader becomes readable if it's garbage collected:
      unreadable, _writer = IO.pipe

      monitor1 = subject.register(readable1, :r)
      monitor2 = subject.register(readable2, :r)
      monitor3 = subject.register(unreadable, :r)

      readables = []
      result = subject.select { |monitor| readables << monitor }
      expect(result).to eq(2)

      expect(readables).to include monitor1
      expect(readables).to include monitor2
      expect(readables).not_to include monitor3
    end

    it "raises IOError if asked to select on a closed selector" do
      subject.close

      expect { subject.select(0) }.to raise_exception IOError
    end
  end

  it "closes" do
    subject.close
    expect(subject).to be_closed
  end

  context "GC compaction", if: NIO.engine == "libev" do
    it "preserves registered monitors and values across GC.compact" do
      skip "GC.compact not supported" unless GC.respond_to?(:compact)

      pipes = Array.new(16) { IO.pipe }
      monitors = pipes.each_with_index.map do |(r, _w), idx|
        monitor = subject.register(r, :r)
        monitor.value = { index: idx, label: +"monitor-#{idx}" }
        monitor
      end

      # Allocate and discard objects to encourage heap movement during compaction
      Array.new(500) { +"padding" }.clear
      GC.compact

      monitors.each_with_index do |monitor, idx|
        r, w = pipes[idx]
        expect(subject).to be_registered(r)
        expect(monitor.io).to equal(r)
        expect(monitor.selector).to equal(subject)
        expect(monitor.interests).to eq(:r)
        expect(monitor.value).to eq(index: idx, label: "monitor-#{idx}")

        w << "x"
      end

      selected = subject.select(1)
      expect(selected.size).to eq(monitors.size)
      expect(selected).to match_array(monitors)

      yielded = []
      count = subject.select(1) { |m| yielded << m }
      expect(count).to eq(monitors.size)
      expect(yielded).to match_array(monitors)

      pipes.each do |r, w|
        subject.deregister(r)
        r.close
        w.close
      end
      expect(subject).to be_empty
    end

    it "handles GC.compact while another thread is blocked in select" do
      skip "GC.compact not supported" unless GC.respond_to?(:compact)

      monitor = subject.register(reader, :r)
      monitor.value = +"live-payload"

      ready = Queue.new
      select_thread = Thread.new do
        ready << true
        subject.select(2)
      end

      ready.pop
      Thread.pass until select_thread.status == "sleep" || !select_thread.alive?

      Array.new(500) { +"padding" }.clear
      GC.compact

      writer << "ping"
      selected = select_thread.value

      expect(selected).to eq([monitor])
      expect(selected.first.value).to eq("live-payload")
      expect(reader.read(4)).to eq("ping")
    end
  end

  context "uninitialized selector" do
    it "safely handles empty? and registered? on an allocated selector" do
      skip "C extension specific" unless NIO.engine == "libev"

      uninitialized = described_class.allocate
      expect(uninitialized).to be_empty
      expect(uninitialized).not_to be_registered(reader)
    end
  end

  if defined?(Ractor)
    context "Ractor safety" do
      it "operates safely inside a non-main Ractor" do
        skip "Ractor requires C extension" unless NIO.engine == "libev"

        ractor = Ractor.new do
          selector = NIO::Selector.new
          r, w = IO.pipe
          monitor = selector.register(r, :r)
          monitor.value = "ractor-ok"

          w << "hi"
          selected = selector.select(1)
          payload = selected.first.value
          data = r.read(2)

          selector.deregister(r)
          selector.close
          r.close
          w.close

          [payload, data, selector.closed?, monitor.closed?]
        end

        result = ractor.respond_to?(:value) ? ractor.value : ractor.take
        expect(result).to eq(["ractor-ok", "hi", true, true])
      end
    end
  end

  context "with a nested call to #select", if: NIO.engine == "libev" do
    let(:pipes) { Array.new(3) { IO.pipe } }
    let!(:monitors) { pipes.map { |reader, _| subject.register(reader, :r) } }

    before { pipes.each { |_, writer| writer << "ohai" } }
    after { pipes.flatten.each(&:close) }

    it "keeps yielding monitors after a nested call without a block is interrupted" do
      selected = []

      subject.select(1) do |monitor|
        selected << monitor
        next if selected.size > 1

        begin
          Timeout.timeout(0.1) { loop { subject.select(1) } }
        rescue Timeout::Error
          # Ignore
        end
      end

      expect(selected.uniq).to match_array(monitors)
    end
  end

  context "when closed by the block given to #select", if: NIO.engine == "libev" do
    let(:pipes) { Array.new(3) { IO.pipe } }
    let!(:monitors) { pipes.map { |reader, _| subject.register(reader, :r) } }

    before { pipes.each { |_, writer| writer << "ohai" } }
    after { pipes.flatten.each(&:close) }

    it "stops selecting monitors" do
      selected = []

      ready = subject.select(1) do |monitor|
        selected << monitor
        subject.close
        expect(subject).to be_closed
        expect { monitor.interests = :w }.to raise_error(IOError)
      end

      expect(ready).to eq(1)
      expect(selected.size).to eq(1)
      expect { subject.select(0) }.to raise_error(IOError)
      monitors.each(&:close)
    end

    it "can be closed by a nested call to #select" do
      subject.select(1) do
        subject.select(0) { subject.close } unless subject.closed?
      end

      expect(subject).to be_closed
    end

    it "can raise an exception after closing the selector" do
      expect do
        subject.select(1) do
          subject.close
          raise "example"
        end
      end.to raise_error("example")

      expect(subject).to be_closed
    end
  end
end
