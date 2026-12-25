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

    after { subject.close }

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

    it "measures the timeout from the start of each select call", if: NIO.engine == "libev" do
      subject.select(0)
      IO.select(nil, nil, nil, 0.05)

      start = Process.clock_gettime(Process::CLOCK_MONOTONIC)
      expect(subject.select(0.05)).to be_nil
      expect(Process.clock_gettime(Process::CLOCK_MONOTONIC) - start).to be >= 0.045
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

  context "interrupted libev waits", if: NIO.engine == "libev" && RUBY_ENGINE == "ruby" do
    def selecting_thread(&block)
      @thread = Thread.new(&block)
      Timeout.timeout(3) do
        Thread.pass until @thread.status == "sleep" || !@thread.alive?
      end
    end

    after do
      @thread.kill.join if @thread
      subject.close
    end

    it "keeps waiting for IO after a thread wakeup" do
      IO.pipe do |input, output|
        monitor = subject.register(input, :r)
        selecting_thread { subject.select }
        @thread.wakeup
        expect(@thread.join(0.05)).to be_nil
        output.write("x")
        expect(@thread.join(2)).to be_truthy
        expect(@thread.value).to eq [monitor]
      end
    end

    def expect_interrupted_wait_to_resume
      selecting_thread { subject.select { |monitor| raise "Unexpected IO: #{monitor}" } }
      @thread.wakeup
      expect(@thread.join(0.05)).to be_nil
      subject.wakeup
      expect(@thread.join(2)).to be_truthy
      expect(@thread.value).to eq 0
    end

    it "still honors an explicit selector wakeup after an interruption" do
      expect_interrupted_wait_to_resume
    end

    it "resets the ready count after breaking out of a select block" do
      IO.pipe do |input, output|
        subject.register(input, :r)
        output.write("x")
        expect(subject.select(0) { break input.read(1) }).to eq "x"
        expect_interrupted_wait_to_resume
      end
    end

    it "resets the ready count after a select block raises" do
      IO.pipe do |input, output|
        subject.register(input, :r)
        output.write("x")
        expect do
          subject.select(0) do
            input.read(1)
            raise "selection failed"
          end
        end.to raise_error(RuntimeError, "selection failed")
        expect_interrupted_wait_to_resume
      end
    end

    it "does not resume waiting after a nested select is aborted" do
      IO.pipe do |input, output|
        subject.register(input, :r)
        output.write("x")
        aborted = false

        @thread = Thread.new do
          subject.select do
            input.read(1)
            begin
              Timeout.timeout(0.05) { subject.select }
            rescue Timeout::Error
              aborted = true
            end
          end
        end

        expect(@thread.join(2)).to be_truthy
        expect(aborted).to be true
        expect(@thread.value).to eq 1
      end
    end

    it "consumes a selector wakeup racing with an interruption only once" do
      selecting_thread { subject.select }
      @thread.wakeup
      subject.wakeup
      expect(@thread.join(2)).to be_truthy
      expect(@thread.value).to eq []

      start = Process.clock_gettime(Process::CLOCK_MONOTONIC)
      expect(subject.select(0.05)).to be_nil
      expect(Process.clock_gettime(Process::CLOCK_MONOTONIC) - start).to be >= 0.045
    end

    it "stops waiting if a signal handler closes the selector",
       if: NIO.engine == "libev" && RUBY_ENGINE == "ruby" && Signal.list.key?("USR1") do
      selector = subject
      waiter = Thread.current
      previous = Signal.trap("USR1") { selector.close }

      begin
        sender = Thread.new do
          Thread.pass until waiter.status == "sleep"
          Process.kill("USR1", Process.pid)
        end

        expect(Timeout.timeout(3) { selector.select }).to be_nil
        expect(selector).to be_closed
      ensure
        sender.kill.join if sender
        Signal.trap("USR1", previous)
      end
    end

    it "keeps the original deadline across repeated thread wakeups" do
      selecting_thread do
        start = Process.clock_gettime(Process::CLOCK_MONOTONIC)
        result = subject.select(0.2)
        [result, Process.clock_gettime(Process::CLOCK_MONOTONIC) - start]
      end

      Timeout.timeout(2) do
        until @thread.join(0.02)
          begin
            @thread.wakeup
          rescue ThreadError
            raise if @thread.alive?
          end
        end
      end
      result, elapsed = @thread.value
      expect(result).to be_nil
      expect(elapsed).to be_between(0.19, 1.0)
    end
  end

  context "wakeup" do
    let(:select_precision) {0.2}

    after { subject.close }

    it "returns an empty array for a pending wakeup only once", if: NIO.engine == "libev" do
      subject.wakeup
      expect(subject.select(1)).to eq []
      expect(subject.select(0)).to be_nil
    end

    it "returns zero without yielding for a pending wakeup", if: NIO.engine == "libev" do
      subject.wakeup
      expect(subject.select(1) { raise "Unexpected IO" }).to eq 0
      expect(subject.select(0)).to be_nil
    end

    it "reports a wakeup only when drained after a timeout",
       if: NIO.engine == "libev" && RUBY_ENGINE == "ruby" && Signal.list.key?("USR1") do
      selector = subject
      waiter = Thread.current

      # Give the sender time to deliver USR1 even on busy CI runners.
      timeout = 0.5
      previous = Signal.trap("USR1") do
        # Keep libev from polling the wakeup pipe again until the
        # original select deadline has passed.
        selector.wakeup
        sleep(timeout + 0.05)
      end

      begin
        sender = Thread.new do
          Thread.pass until waiter.status == "sleep"
          Process.kill("USR1", Process.pid)
        end

        expect(selector.select(timeout)).to be_nil
        expect(selector.select(0)).to eq []
        expect(selector.select(0)).to be_nil
      ensure
        sender.kill.join if sender
        Signal.trap("USR1", previous)
      end
    end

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
