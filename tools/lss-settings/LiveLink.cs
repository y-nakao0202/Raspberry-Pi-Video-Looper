using System;
using System.Collections.Generic;
using System.IO.Ports;
using System.Security;
using System.Text;
using System.Threading;
using Microsoft.Win32;

namespace Lss
{
    // LSS over its USB serial port. While LSS is a USB drive, it is a
    // serial port too (the Linux gadget g_acm_ms), and lss-player --live
    // shows on its screen and LEDs what the settings screen sets.
    //
    // Lines of text each way. To LSS: hello, leds, config K=V ...,
    // source demo, source video NAME, stop. From LSS: lss 1 (to hello),
    // leds ring=1|0 tape=1|0, ok ..., error ...
    //
    // Every few seconds, it asks which LEDs are plugged in (leds): the page
    // greys out those that are not.
    //
    // A thread of its own looks for the port, opens it, and sends; another
    // reads. The callbacks come on those threads.
    sealed class LiveLink : IDisposable
    {
        // g_acm_ms: Linux Foundation, composite gadget ACM + mass storage
        const string DeviceId = "VID_1D6B&PID_0106";

        public enum State { None, Waiting, Ready }

        // How often to ask which LEDs are plugged in
        static readonly TimeSpan PollEvery = TimeSpan.FromSeconds(3);

        readonly object gate = new object();
        readonly AutoResetEvent wake = new AutoResetEvent(false);
        readonly LinkedList<string> queue = new LinkedList<string>();
        readonly Action<State, string> onState;
        readonly Action<string> onReply;
        readonly Thread worker;

        volatile bool closing;
        volatile bool answered;
        volatile SerialPort lost;
        SerialPort port;
        State state = State.None;
        int timeouts;
        DateTime lastPoll;

        public LiveLink(Action<State, string> onState, Action<string> onReply)
        {
            this.onState = onState;
            this.onReply = onReply;
            worker = new Thread(Run) { IsBackground = true, Name = "LSS link" };
            worker.Start();
        }

        public State Current
        {
            get { lock (gate) return state; }
        }

        public string PortName
        {
            get { lock (gate) return port == null ? null : port.PortName; }
        }

        // A device came or went: look again now
        public void Rescan()
        {
            wake.Set();
        }

        // Sends a line once LSS answers; dropped before. Settings not sent
        // yet are replaced by newer ones: only the latest count.
        public void Send(string line)
        {
            lock (gate)
            {
                if (state != State.Ready)
                    return;

                if (line.StartsWith("config ") && queue.Last != null && queue.Last.Value.StartsWith("config "))
                    queue.Last.Value = line;
                else
                    queue.AddLast(line);
            }

            wake.Set();
        }

        void Run()
        {
            while (!closing)
            {
                var gone = lost;
                if (gone != null)
                {
                    lost = null;
                    if (gone == port)
                        Drop();
                }

                if (port == null)
                {
                    var name = FindPort();
                    if (name != null)
                        Open(name);

                    if (port == null)
                    {
                        wake.WaitOne(1500);
                        continue;
                    }
                }

                if (state != State.Ready)
                {
                    // lss-player --live answers once it has the port: it
                    // starts a moment after LSS shows up as a drive
                    answered = false;
                    if (!Write("hello"))
                        continue;

                    for (int i = 0; i < 20 && !answered && lost == null && !closing; i++)
                        Thread.Sleep(100);

                    if (answered)
                    {
                        SetState(State.Ready);
                        lastPoll = DateTime.MinValue;
                    }
                    else
                    {
                        wake.WaitOne(1000);
                    }
                    continue;
                }

                if (DateTime.UtcNow - lastPoll >= PollEvery)
                {
                    lastPoll = DateTime.UtcNow;
                    Write("leds");
                    continue;
                }

                string line = null;
                lock (gate)
                {
                    if (queue.First != null)
                    {
                        line = queue.First.Value;
                        queue.RemoveFirst();
                    }
                }

                if (line == null)
                    wake.WaitOne(1000);
                else
                    Write(line);
            }
        }

        // The COM port of LSS, if it is there now
        static string FindPort()
        {
            try
            {
                var present = new HashSet<string>(SerialPort.GetPortNames(), StringComparer.OrdinalIgnoreCase);
                if (present.Count == 0)
                    return null;

                // Each USB socket LSS was in has a key of its own, with its
                // own COM port: the one there now is the one present
                using (var usb = Registry.LocalMachine.OpenSubKey(@"SYSTEM\CurrentControlSet\Enum\USB"))
                {
                    if (usb == null)
                        return null;

                    foreach (var device in usb.GetSubKeyNames())
                    {
                        if (!device.StartsWith(DeviceId, StringComparison.OrdinalIgnoreCase))
                            continue;

                        using (var d = usb.OpenSubKey(device))
                        {
                            if (d == null)
                                continue;

                            foreach (var instance in d.GetSubKeyNames())
                            {
                                using (var p = d.OpenSubKey(instance + @"\Device Parameters"))
                                {
                                    var name = p == null ? null : p.GetValue("PortName") as string;
                                    if (name != null && present.Contains(name))
                                        return name;
                                }
                            }
                        }
                    }
                }
            }
            catch (SecurityException)
            {
            }
            catch (UnauthorizedAccessException)
            {
            }
            catch (System.IO.IOException)
            {
            }

            return null;
        }

        void Open(string name)
        {
            var p = new SerialPort(name, 115200)
            {
                DtrEnable = true,
                RtsEnable = true,
                NewLine = "\n",
                Encoding = new UTF8Encoding(false),
                WriteTimeout = 1500,
                ReadTimeout = SerialPort.InfiniteTimeout,
            };

            try
            {
                p.Open();
            }
            catch (Exception)
            {
                // Gone again, or another program has it
                p.Dispose();
                return;
            }

            lock (gate)
            {
                port = p;
                queue.Clear();
            }

            timeouts = 0;
            SetState(State.Waiting);

            new Thread(() => Read(p)) { IsBackground = true, Name = "LSS read" }.Start();
        }

        void Read(SerialPort p)
        {
            try
            {
                for (;;)
                {
                    var line = p.ReadLine().TrimEnd('\r');

                    if (line.StartsWith("lss "))
                        answered = true;
                    else if (line.Length > 0)
                        onReply(line);
                }
            }
            catch (Exception)
            {
                // Unplugged, or closed
            }

            if (!closing)
            {
                lost = p;
                wake.Set();
            }
        }

        bool Write(string line)
        {
            try
            {
                port.Write(line + "\n");
                timeouts = 0;
                return true;
            }
            catch (TimeoutException)
            {
                // No one reads on LSS (lss-player --live is not up, or has
                // gone): try again later
                try
                {
                    port.DiscardOutBuffer();
                }
                catch (Exception)
                {
                }

                if (++timeouts >= 3 && state == State.Ready)
                    SetState(State.Waiting);
                return false;
            }
            catch (Exception)
            {
                Drop();
                return false;
            }
        }

        void Drop()
        {
            var p = port;

            lock (gate)
            {
                port = null;
                queue.Clear();
            }

            SetState(State.None);

            if (p != null)
            {
                try
                {
                    p.Close();
                }
                catch (Exception)
                {
                }
            }
        }

        void SetState(State s)
        {
            string name;

            lock (gate)
            {
                if (state == s)
                    return;
                state = s;
                if (s != State.Ready)
                    queue.Clear();
                name = port == null ? null : port.PortName;
            }

            onState(s, name);
        }

        // LSS stops showing, and the port is let go
        public void Dispose()
        {
            closing = true;
            wake.Set();
            worker.Join(3000);

            var p = port;
            if (p == null)
                return;

            try
            {
                if (state == State.Ready)
                {
                    p.WriteTimeout = 500;
                    p.Write("stop\n");
                }
            }
            catch (Exception)
            {
            }

            try
            {
                p.Close();
            }
            catch (Exception)
            {
            }
        }
    }
}
