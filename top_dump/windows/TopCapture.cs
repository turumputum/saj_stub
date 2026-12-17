// Build with .NET Framework 4.x csc. No NuGet, internet, Python or ESP-IDF required.
using System;
using System.IO;
using System.IO.Ports;
using System.Text;
using System.Collections.Generic;
using System.Globalization;
using System.Diagnostics;
using System.Threading;

class TopCapture {
    static bool cancel;
    static readonly Encoding Utf8 = new UTF8Encoding(true);
    static string Field(string s,string key) {
        foreach(string part in s.Split(' ')) if(part.StartsWith(key+"=")) return part.Substring(key.Length+1);
        return "?";
    }
    static int Number(string s,string key) {
        int n;
        return int.TryParse(Field(s,key),out n) ? n : -1;
    }
    static int Word(string s,int offset) {
        return int.Parse(s.Substring(2*offset,4),NumberStyles.HexNumber,CultureInfo.InvariantCulture);
    }
    class Session {
        public string id;
        public int rx,f5,tx,fail,groups,malformed;
        public int[] counts = new int[85];
        public string[] data = new string[85];
        public string status = "";
        public Session(string name) { id=name; }
        public void Add(string line) {
            if(line.StartsWith("TOP1 ")) { status=line; return; }
            var p=line.Split(' ');
            if(p.Length!=6) {malformed++; return;}
            if(p[1]=="TX_OK") {++tx;return;}
            if(p[1]=="TX_FAIL" || p[1]=="TX_TIMEOUT") {++fail;return;}
            if(p[1]!="RX") {malformed++;return;}
            ++rx;
            if(p[2]!="EXT" || p[3]!="000000F5" || p[4]!="8" || p[5].Length!=16) return;
            ulong value;
            if(!ulong.TryParse(p[5],NumberStyles.HexNumber,CultureInfo.InvariantCulture,out value)) {malformed++;return;}
            int g=(int)(value>>56);
            if(g==0 || g>84)return;
            f5++;
            if(counts[g]++==0) groups++;
            data[g]=p[5];
        }
        public int Cell(int i) {
            string d=data[7+(i-1)/3];
            return d==null ? -1 : Word(d,1+2*((i-1)%3));
        }
        public int LiveCells() {
            int n=0;
            for(int i=1;i<=84;i++)if(Cell(i)>0 && Cell(i)!=65535) n++;
            return n;
        }
        public string Missing() {
            var a=new List<string>();
            for(int i=1;i<=34;i++) if(counts[i]==0)a.Add(i.ToString("X2"));
            return string.Join(" ",a.ToArray());
        }
        public void Summary(TextWriter w) {
            w.WriteLine("Сеанс {0}. RX {1}, TOP F5 {2}, TX_OK {3}, TX_FAIL/timeout {4}, групп {5}, повреждённых строк {6}",
                        id,rx,f5,tx,fail,groups,malformed);
            w.WriteLine("Ячейки с данными (кроме 0000 и FFFF) {0}/84",LiveCells());
            w.WriteLine("Не получены группы из 01..22 HEX — "+(Missing()==""?"нет пропусков":Missing()));
            if(data[2]!=null) w.WriteLine("Число последовательно соединённых ячеек по группе 02 — "+Word(data[2],1));
            if(data[3]!=null) w.WriteLine("Сырые U / I / P — {0} / {1} / {2}",Word(data[3],1),Word(data[3],3),Word(data[3],5));
            if(data[4]!=null) w.WriteLine("SOC raw — "+Word(data[4],3));
            if(data[6]!=null) w.WriteLine("Статус raw — 0x"+data[6].Substring(6,4));
            if(status!="") w.WriteLine(status);
            if(f5==0) w.WriteLine("НЕТ ДАННЫХ TOP. См. инструкцию перед отъездом.");
            else if(LiveCells()!=84 || Missing()!="" || Word(data[2],1)!=84)
                w.WriteLine("НЕПОЛНЫЕ ДАННЫЕ или другое число ячеек. Сохраните и повторите.");
            else w.WriteLine("Есть группы 01..22 и значения 84 ячеек. Это проверка охвата, не оценка состояния батареи.");
        }
    }

    class Lines {
        public SerialPort port;
        readonly Queue<string> lines=new Queue<string>();
        StringBuilder buf=new StringBuilder();
        public string Next() {
            if(lines.Count>0) return lines.Dequeue();
            string s=port.ReadExisting();
            if(s.Length==0){Thread.Sleep(10);return null;}
            foreach(char c in s) {
                if(c=='\n'){lines.Enqueue(buf.ToString());buf.Length=0;}
                else if(c!='\r' && buf.Length<400) buf.Append(c);
            }
            return lines.Count==0 ? null : lines.Dequeue();
        }
    }
    static void Save(string dir, List<Session> sessions,string result) {
        using(var txt=new StreamWriter(Path.Combine(dir,"REPORT.txt"),false,Utf8))
        using(var csv=new StreamWriter(Path.Combine(dir,"groups.csv"),false,Utf8))
        using(var cells=new StreamWriter(Path.Combine(dir,"cells.csv"),false,Utf8)) {
            csv.WriteLine("session;group_hex;count;last_payload_hex;word1_raw;word2_raw;word3_raw;byte7_raw");
            cells.WriteLine("session;cell;group_hex;last_raw");
            txt.WriteLine(result);
            txt.WriteLine("Последние значения групп могут относиться к разным циклам. Единицы не установлены.");
            foreach(Session q in sessions) {
                q.Summary(txt);
                if(q==sessions[sessions.Count-1]) q.Summary(Console.Out);
                for(int g=1;g<=84;g++) {
                    string d=q.data[g];
                    if(d!=null) csv.WriteLine("{0};{1:X2};{2};0x{3};{4};{5};{6};{7}",q.id,g,q.counts[g],d,
                                    Word(d,1),Word(d,3),Word(d,5),Convert.ToInt32(d.Substring(14),16));
                }
                for(int i=1;i<=84;i++) cells.WriteLine("{0};{1};{2:X2};{3}",q.id,i,7+(i-1)/3,
                                    q.Cell(i)<0?"":q.Cell(i).ToString());
            }
        }
        Console.WriteLine(result);
        Console.WriteLine("Папка с результатами — "+dir);
    }
    static string MakeDir(string mode) {
        string path=Path.Combine(AppDomain.CurrentDomain.BaseDirectory,"DUMPS",
                       DateTime.Now.ToString("yyyyMMdd_HHmmss_fff")+"_"+mode);
        Directory.CreateDirectory(path);
        return path;
    }
    static void SelfTest() {
        var q=new Session("12345678");
        for(int i=1;i<=84;i++)
            q.Add("133 RX EXT 000000F5 8 "+i.ToString("X2")+(i==2?"00540CE40CE400":"0CE40CE40CE400"));
        q.Add("220 RX STD 000000F5 8 03FFFFFFFFFFFFFF");
        q.Add("221 TX_OK EXT 000000F4 3 1C0002");
        if(q.f5!=84 || q.rx!=85 || q.groups!=84 || q.LiveCells()!=84 || q.Cell(84)!=3300 ||
           q.Cell(1)!=3300 || q.tx!=1 || q.Missing()!="" || Word(q.data[2],1)!=84)
            throw new Exception("Parser self-test failed");
        q.Summary(Console.Out);
        Console.WriteLine("SELFTEST PASS");
    }
    static void Run(string name,string mode) {
        using(var port=new SerialPort(name,115200,Parity.None,8,StopBits.One)) {
            port.ReadBufferSize=131072;
            port.WriteTimeout=1000;
            port.DtrEnable=true;
            port.RtsEnable=false;
            port.Open();
            var reader=new Lines {port=port};
            var time=Stopwatch.StartNew();
            // USB Serial/JTAG can replay many seconds of buffered status lines on open.
            // Drain the backlog and wait for the next current TOP1 status before issuing commands.
            string hello=null;
            var quiet=Stopwatch.StartNew();
            bool fresh=false;
            while(time.Elapsed.TotalSeconds<12) {
                var s=reader.Next();
                if(s==null) {
                    if(quiet.ElapsedMilliseconds>=200) fresh=true;
                    continue;
                }
                quiet.Restart();
                if(s.StartsWith("TOP1 ") && s.Contains(" free_pages=")) {
                    hello=s;
                    if(fresh || time.ElapsedMilliseconds>=1800) break;
                }
            }
            if(time.Elapsed.TotalSeconds>=12)hello=null;
            if(hello==null) throw new Exception("Нет сигнатуры TOP1. Проверьте порт, прошивку и USB-кабель.");
            Console.WriteLine(hello);
            if(mode=="CHECK") return;
            if(!hello.StartsWith("TOP1 IDLE ")) {
                if(mode=="STOP") {
                    port.Write("\nTOP STOP\n");
                    time.Restart();
                    while(time.Elapsed.TotalSeconds<5) {
                        var answer=reader.Next();
                        if(answer!=null && (answer.StartsWith("END ") || answer.StartsWith("TOP1 IDLE "))) {
                            Console.WriteLine(answer); return;
                        }
                    }
                    throw new Exception("Нет подтверждения STOP.");
                }
                throw new Exception("Идёт запись. Дождитесь окончания либо используйте пункт 5, затем пункт 3.");
            }
            if(mode=="STOP")return;
            bool dump=mode=="DUMP";
            string folder=MakeDir(mode);
            var sessions=new List<Session>();
            string result="Сеанс прерван. При необходимости выгрузите архив с платы.";
            bool begun=false,stopping=false;
            int lastFlush=0,records=0;
            Session q=null;
            Console.WriteLine("Запись в "+folder);
            Console.WriteLine(dump?"Чтение всей памяти. Дождитесь DUMP_END.":"До 180 секунд. Завершить раньше — Q.");
            using(var log=new StreamWriter(Path.Combine(folder,"raw.log"),false,Encoding.ASCII,65536)) {
                log.WriteLine("# TOP1 CAN B 250000 time_us "+DateTimeOffset.Now.ToString("o")+" "+name+" "+mode);
                log.WriteLine("# "+hello);
                log.Flush();
                try {
                    port.Write("\nTOP "+mode+"\n");
                    time.Restart();
                    var silence=Stopwatch.StartNew();
                    while(true) {
                        if(silence.Elapsed.TotalSeconds>12 || (!begun && time.Elapsed.TotalSeconds>12) ||
                           (!dump && time.Elapsed.TotalSeconds>198)) throw new Exception("Таймаут связи USB.");
                        if(time.ElapsedMilliseconds-lastFlush>=500) {
                            log.Flush();
                            lastFlush=(int)time.ElapsedMilliseconds;
                            if(!Console.IsInputRedirected && Console.KeyAvailable && Console.ReadKey(true).Key==ConsoleKey.Q) cancel=true;
                            if(cancel && !stopping) {
                                if(dump)break;
                                port.Write("\nTOP STOP\n"); stopping=true;
                            }
                        }
                        string line=reader.Next();
                        if(line==null)continue;
                        silence.Restart();
                        log.WriteLine(line);
                        if(line.StartsWith("SESSION ")) {
                            begun=true;
                            q=new Session(line.Substring(8));
                            sessions.Add(q);
                            Console.WriteLine(line);
                        } else if(line.StartsWith("TOP1 ")) {
                            if(q!=null) {
                                if(line.StartsWith("TOP1 IDLE ")) break;
                                q.Add(line);
                                Console.WriteLine("{0,3} с | RX {1} | F5 {2} | ячейки {3}/84 | TX {4} | сбои TX {5} | потери CAN/USB {6}/{7}",
                                    Field(line,"sec"),q.rx,q.f5,q.LiveCells(),q.tx,q.fail,Field(line,"lost"),Field(line,"usb_lost"));
                                if(Number(line,"flash_error")!=0 || Number(line,"free_pages")==0)
                                    Console.WriteLine("Память платы недоступна или полна. Сохраняйте файл на ноутбуке.");
                                if(Number(line,"other")==1) Console.WriteLine("Другие кадры. Передача запросов заблокирована.");
                            }
                        } else if(line.StartsWith("END ") && !dump && q!=null && line.Substring(4)==q.id) {
                            bool ok=Number(q.status,"lost")==0 && Number(q.status,"usb_lost")==0 &&
                                Number(q.status,"rx")==q.rx && Number(q.status,"fail")==q.fail &&
                                Number(q.status,"tx")==q.tx && q.malformed==0;
                            result=ok?"Запись завершена. Счётчики совпадают.":"Есть потери или неполный статус. Выгрузите архив и повторите запись.";
                            break;
                        } else if(line=="DUMP_BEGIN") begun=true;
                        else if(line.StartsWith("DUMP_END ") && dump) {
                            result=line+(Number(line,"records")==records && Number(line,"bad_pages")==0 ?
                                " — проверка числа записей и CRC страниц пройдена.":" — проверьте потери, повторите выгрузку.");
                            break;
                        } else if(line=="BUS_OFF" || line=="BUS_NOT_READY" || line=="DUMP_INTERRUPTED")
                            throw new Exception(line+" Проверьте подключение.");
                        else if(q!=null) {
                            q.Add(line);
                            if(dump && ++records%10000==0) Console.WriteLine("Прочитано кадров "+records);
                        }
                    }
                } finally {
                    log.Flush();
                    Save(folder,sessions,result);
                }
            }
        }
    }

    static int Main(string[] args) {
        Console.OutputEncoding=new UTF8Encoding(false);
        Console.CancelKeyPress += delegate(object sender, ConsoleCancelEventArgs ev){ev.Cancel=true;cancel=true;};
        int rc=0;
        try {
            if(args.Length==1 && args[0]=="--test"){SelfTest();return 0;}
            bool interactive=args.Length==0;
            Console.WriteLine("TOP BMS V9.8   |   CAN B 250 кбит/с   |   без инвертора");
            Console.WriteLine("Доступны "+string.Join(", ",SerialPort.GetPortNames()));
            if(interactive) Console.Write("Номер USB-порта платы, например 167 → ");
            string name=(interactive?Console.ReadLine():args[0]).Trim().ToUpperInvariant();
            if(!name.StartsWith("COM")) name="COM"+name;
            int id;
            if(!int.TryParse(name.Substring(3),out id)||id<1)throw new Exception("Проверьте номер COM.");
            if(interactive) Console.WriteLine(
              "1  Приём 180 с без запросов (ACK работает)\n"+
              "2  Опрос TOP V9.8, если нет данных. Только отдельная шина TOP!\n"+
              "3  Выгрузить все записи с платы\n"+
              "4  Проверить USB без записи\n"+
              "5  Остановить автономную запись");
            string choice=interactive?Console.ReadLine().Trim():args[1];
            if(choice=="2") {
                if(!interactive) throw new Exception("Для запроса нужен ручной запуск.");
                Console.WriteLine("Будут разрешены только флаги связи F4 1C/10 00 02. Подтвердите вводом 84 и Enter.");
                if(Console.ReadLine().Trim()!="84")return 1;
            }
            switch(choice) {
                case "1":Run(name,"READ");break;
                case "2":Run(name,"AUTO");break;
                case "3":Run(name,"DUMP");break;
                case "4":Run(name,"CHECK");break;
                case "5":Run(name,"STOP");break;
                default:throw new Exception("Выберите пункт от 1 до 5.");
            }
        } catch(Exception e) {
            Console.WriteLine("Ошибка — "+e.Message);
            Console.WriteLine("Закройте терминал COM. Сохраните имеющиеся файлы. Смотрите START_RU.txt.");
            rc=1;
        }
        if(args.Length==0) {Console.WriteLine("Для выхода нажмите Enter.");Console.ReadLine();}
        return rc;
    }
}
