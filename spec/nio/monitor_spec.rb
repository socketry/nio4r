# frozen_string_literal: true

# Released under the MIT License.
# Copyright, 2011-2018, by Tony Arcieri.
# Copyright, 2012, by Logan Bowers.
# Copyright, 2015, by Tiago Cardoso.
# Copyright, 2015, by Upekshe Jayasekera.
# Copyright, 2018-2023, by Samuel Williams.

require "spec_helper"
require "socket"

RSpec.describe NIO::Monitor do
  let(:addr) { "127.0.0.1" }

  let(:reader) { TCPServer.new(addr, 0) }
  let(:port) { reader.local_address.ip_port }
  let(:writer) { TCPSocket.new(addr, port) }

  let(:selector) { NIO::Selector.new }

  subject(:monitor) { selector.register(writer, :rw) }
  subject(:peer)    { selector.register(reader, :r) }

  before { reader }
  before { writer }
  after  { reader.close }
  after  { writer.close }
  after  { selector.close }

  # The event loop refers to monitors directly, so they must be registered with the selector.
  describe ".new", if: NIO.engine == "libev" do
    it "registers the monitor with the selector" do
      monitor = described_class.new(writer, :w, selector)
      expect(selector).to be_registered(writer)
      expect(selector.select(1)).to eq([monitor])

      monitor.close
      expect(selector).to be_empty
    end

    it "isn't garbage collected while it's registered" do
      # Avoid leaving a reference to the monitor on the stack:
      Thread.new { described_class.new(writer, :w, selector).value = :example }.join
      Array.new(100) { Object.new }
      GC.start

      expect(selector.select(1).map(&:value)).to eq([:example])
    end

    it "raises ArgumentError if the IO is already registered" do
      monitor
      expect { described_class.new(writer, :r, selector) }.to raise_error(ArgumentError)
      expect(selector.select(1)).to eq([monitor])
    end

    it "raises IOError if the selector is closed" do
      selector.close
      expect { described_class.new(writer, :r, selector) }.to raise_error(IOError, "selector is closed")
    end

    it "can't be initialized again" do
      expect { monitor.send(:initialize, writer, :r, selector) }.to raise_error(RuntimeError)
      expect(monitor.interests).to eq(:rw)
    end
  end

  describe "#interests" do
    it "knows its interests" do
      expect(peer.interests).to eq(:r)
      expect(monitor.interests).to eq(:rw)
    end
  end

  describe "#interests=" do
    it "can set interests to nil" do
      expect(monitor.interests).not_to eq(nil)
      monitor.interests = nil
      expect(monitor.interests).to eq(nil)
    end

    it "changes the interest set" do
      expect(monitor.interests).not_to eq(:w)
      monitor.interests = :w
      expect(monitor.interests).to eq(:w)
    end

    it "raises EOFError if interests are changed after the monitor is closed" do
      monitor.close
      expect { monitor.interests = :rw }.to raise_error(EOFError)
    end

    it "raises IOError if interests are changed after the selector is closed", if: NIO.engine == "libev" do
      monitor
      selector.close
      expect { monitor.interests = :r }.to raise_error(IOError, "selector is closed")
    end
  end

  describe "#add_interest" do
    it "sets a new interest if it isn't currently registered" do
      monitor.interests = :r
      expect(monitor.interests).to eq(:r)

      expect(monitor.add_interest(:w)).to eq(:rw)
      expect(monitor.interests).to eq(:rw)
    end

    it "acts idempotently" do
      monitor.interests = :r
      expect(monitor.interests).to eq(:r)

      expect(monitor.add_interest(:r)).to eq(:r)
      expect(monitor.interests).to eq(:r)
    end

    it "raises ArgumentError if given a bogus option" do
      expect { monitor.add_interest(:derp) }.to raise_error(ArgumentError)
    end

    it "raises EOFError if the monitor is closed" do
      monitor.close
      expect { monitor.add_interest(:r) }.to raise_error(EOFError)
    end
  end

  describe "#remove_interest" do
    it "removes an interest from the set" do
      expect(monitor.interests).to eq(:rw)

      expect(monitor.remove_interest(:r)).to eq(:w)
      expect(monitor.interests).to eq(:w)
    end

    it "can clear the last interest" do
      monitor.interests = :w
      expect(monitor.interests).to eq(:w)

      expect(monitor.remove_interest(:w)).to be_nil
      expect(monitor.interests).to be_nil
    end

    it "acts idempotently" do
      monitor.interests = :w
      expect(monitor.interests).to eq(:w)

      expect(monitor.remove_interest(:r)).to eq(:w)
      expect(monitor.interests).to eq(:w)
    end

    it "raises ArgumentError if given a bogus option" do
      expect { monitor.add_interest(:derp) }.to raise_error(ArgumentError)
    end

    it "raises EOFError if the monitor is closed" do
      monitor.close
      expect { monitor.remove_interest(:r) }.to raise_error(EOFError)
    end
  end

  describe "#io" do
    it "knows its IO object" do
      expect(monitor.io).to eq(writer)
    end
  end

  describe "#selector" do
    it "knows its selector" do
      expect(monitor.selector).to eq(selector)
    end
  end

  describe "#value=" do
    it "stores arbitrary values" do
      monitor.value = 42
      expect(monitor.value).to eq(42)
    end

    it "can't be changed if the monitor is frozen", unless: NIO.engine == "java" do
      monitor.freeze

      expect { monitor.value = 42 }.to raise_error(FrozenError)
      expect { monitor.interests = :r }.to raise_error(FrozenError)
      expect(monitor.value).to be_nil
      expect(monitor.interests).to eq(:rw)
    end

    it "preserves stored values across GC.compact" do
      skip "GC.compact not supported" unless GC.respond_to?(:compact)

      payload = { key: +"value", list: [1, 2, 3] }
      monitor.value = payload

      Array.new(500) { +"padding" }.clear
      GC.compact

      expect(monitor.value).to equal(payload)
      expect(monitor.io).to equal(writer)
      expect(monitor.selector).to equal(selector)
      expect(monitor.interests).to eq(:rw)
    end
  end

  describe "#readiness" do
    it "knows what operations IO objects are ready for" do
      # For whatever odd reason this breaks unless we eagerly evaluate monitor
      reader_peer = peer
      writer_peer = monitor

      selected = selector.select(0)
      expect(selected).to include(writer_peer)

      expect(writer_peer.readiness).to eq(:w)
      expect(writer_peer).not_to be_readable
      expect(writer_peer).to be_writable

      writer << "testing 1 2 3"

      selected = selector.select(0)
      expect(selected).to include(reader_peer)

      expect(reader_peer.readiness).to eq(:r)
      expect(reader_peer).to be_readable
      expect(reader_peer).not_to be_writable
    end
  end

  describe "#initialize" do
    it "raises IOError when initialized with a closed or uninitialized selector" do
      skip "C extension specific" unless NIO.engine == "libev"

      closed_selector = NIO::Selector.new
      closed_selector.close
      expect { described_class.new(writer, :r, closed_selector) }.to raise_error(IOError)
      expect { described_class.new(writer, :r, NIO::Selector.allocate) }.to raise_error(IOError)
    end

    it "raises RuntimeError when re-initialized on an active monitor" do
      skip "C extension specific" unless NIO.engine == "libev"

      expect { monitor.send(:initialize, reader, :r, selector) }.to raise_error(RuntimeError)
    end
  end

  describe "#close" do
    it "is called when the selector deregisters the IO", unless: NIO.engine == "java" do
      expect(monitor).to receive(:close).with(false).and_call_original

      selector.deregister(writer)
      expect(monitor).to be_closed
    end

    it "closes" do
      expect(monitor).not_to be_closed
      expect(selector.registered?(writer)).to be_truthy

      monitor.close
      expect(monitor).to be_closed
      expect(selector.registered?(writer)).to be_falsey
    end

    it "closes even if the selector has been shutdown" do
      expect(monitor).not_to be_closed
      selector.close # forces shutdown
      expect(monitor).not_to be_closed
      monitor.close
      expect(monitor).to be_closed
    end
  end
end
