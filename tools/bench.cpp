// 입력 크기 n에 따른 성능 실험: 가상 노선망 k = 10 ~ 100을 메모리에서 바로 만들고(CSV 없이),
// 같은 무작위 출발·도착 쌍을 다익스트라·A*·GA로 풀어 평균 계산 시간을 잰다.
// 결과는 화면 표, bench_result.csv, 그래프 SVG 2개(브라우저로 열면 보인다)로 남긴다.
//
// 빌드(윈도우): g++ -O2 -std=c++17 -static tools/bench.cpp -o bench -lws2_32
// 빌드(리눅스·맥): g++ -O2 -std=c++17 tools/bench.cpp -o bench
// 실행: ./bench data [질의 수=100] [k 목록=10,20,30,40,50,60,70,80,90,100] [출발 시각=18:00] [요일=weekday]
//   예) ./bench data                  기본 실험 (평일 18:00 퇴근 시간, k마다 질의 100개)
//       ./bench data 50 10,30,50      빠르게 확인
//       ./bench data 100 10,20,30,40,50,60,70,80,90,100 08:30      출근 시간으로 바꾸기
//
// 측정 방법
//   - 질의: k마다 서로 다른 역 이름 두 개를 무작위로 고른다(시드 고정). 세 알고리즘에 같은 질의를 넣는다.
//   - 경로: 점수 최소(덜 붐비는 경로, by_real = false).
//   - 시간: 다익스트라·A*는 질의마다 3번 재서 가운데 값, GA는 시드가 고정이라 매번 같은 계산이고 오래 걸려서 1번 잰다.
//           노선망 생성과 랜드마크 준비 시간은 질의 시간에 넣지 않고 따로 적는다.
//   - 확인: A*가 다익스트라와 같은 점수를 냈는지 센다.
#define main route_server_main
#include "../route_server.cpp"
#undef main
#include "synthetic.h"
#include <cstdio>
#include <sstream>

using Clock = chrono::steady_clock;
static double ms_since(Clock::time_point t0) { return chrono::duration<double, milli>(Clock::now() - t0).count(); }
static bool same_score(double a, double b) { return fabs(a - b) <= 1e-6 * max(1.0, fabs(b)); }

struct Row {
    int k = 0; size_t stations = 0, nodes = 0; double gen_ms = 0, prep_ms = 0; int queries = 0;
    double ms[3] = {0, 0, 0};         // 0 = 다익스트라, 1 = A*, 2 = GA (질의당 평균)
    double expanded[2] = {0, 0};      // 다익스트라, A* 평균 탐색 수
    int astar_match = 0;              // A*가 다익스트라와 같은 점수를 낸 질의 수
};

// ---------- SVG 꺾은선 그래프 (외부 라이브러리 없이 직접 그린다) ----------
struct Series { string name, color; vector<double> y; };

static string fmt(double v) {
    char b[32];
    if (v >= 100) snprintf(b, sizeof b, "%.0f", v);
    else if (v >= 10) snprintf(b, sizeof b, "%.1f", v);
    else if (v >= 1) snprintf(b, sizeof b, "%.2f", v);
    else snprintf(b, sizeof b, "%.3f", v);
    return b;
}

// 12345 → "12,345"
static string comma(size_t v) {
    string d = to_string(v), o;
    for (size_t i = 0; i < d.size(); i++) { if (i && (d.size() - i) % 3 == 0) o += ','; o += d[i]; }
    return o;
}

// 눈금 글자: 로그 눈금(step = 0)은 fmt, 일반 눈금은 간격에 맞춘 자릿수
static string tick_label(double t, double step) {
    if (step == 0) return fmt(t);
    char b[32];
    snprintf(b, sizeof b, step >= 1 ? "%.0f" : step >= 0.1 ? "%.1f" : "%.2f", t);
    return b;
}

static void write_svg(const string& path, const string& title, const string& subtitle, const string& ylabel,
                      const vector<Row>& rows, const vector<Series>& series, bool log_y) {
    const double W = 820, H = 520, L = 90, R = 150, T = 80, B = 90;
    const double pw = W - L - R, ph = H - T - B;
    double lo = 1e300, hi = -1e300;
    for (auto& s : series) for (double v : s.y) if (!log_y || v > 0) { lo = min(lo, v); hi = max(hi, v); }
    if (lo > hi) { lo = 0; hi = 1; }
    double ylo, yhi;
    vector<double> ticks;
    double step = 0;
    if (log_y) {
        ylo = pow(10, floor(log10(lo))); yhi = pow(10, ceil(log10(hi)));
        if (ylo == yhi) yhi *= 10;
        for (double t = ylo; t <= yhi * 1.0001; t *= 10) ticks.push_back(t);
    } else {
        ylo = 0; step = pow(10, floor(log10(max(hi, 1e-9))));
        if (hi / step < 2) step /= 5; else if (hi / step < 5) step /= 2;
        yhi = ceil(hi / step) * step; if (yhi <= 0) yhi = 1;
        for (double t = 0; t <= yhi + step * 0.01; t += step) ticks.push_back(t);
    }
    auto Y = [&](double v) {
        double f = log_y ? (log10(max(v, ylo)) - log10(ylo)) / (log10(yhi) - log10(ylo)) : (v - ylo) / (yhi - ylo);
        return T + ph * (1 - f);
    };
    int kmin = rows.front().k, kmax = rows.back().k;
    auto X = [&](int k) { return kmax == kmin ? L + pw / 2 : L + pw * (k - kmin) / double(kmax - kmin); };

    ostringstream o;
    o << "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 " << W << " " << H << "' width='" << W << "' height='" << H
      << "' font-family='Malgun Gothic, Apple SD Gothic Neo, sans-serif' font-size='13'>\n"
      << "<rect width='100%' height='100%' fill='white'/>\n"
      << "<text x='" << L << "' y='32' font-size='19' font-weight='bold' fill='#111'>" << title << "</text>\n"
      << "<text x='" << L << "' y='56' fill='#555'>" << subtitle << "</text>\n";
    for (double t : ticks) {
        double y = Y(t);
        o << "<line x1='" << L << "' x2='" << L + pw << "' y1='" << y << "' y2='" << y << "' stroke='#e5e5e5'/>\n"
          << "<text x='" << L - 8 << "' y='" << y + 4 << "' text-anchor='end' fill='#555'>" << tick_label(t, step) << "</text>\n";
    }
    o << "<text transform='translate(22," << T + ph / 2 << ") rotate(-90)' text-anchor='middle' fill='#333'>" << ylabel
      << (log_y ? " (로그 눈금)" : "") << "</text>\n";
    for (auto& r : rows) {
        double x = X(r.k);
        o << "<line x1='" << x << "' x2='" << x << "' y1='" << T + ph << "' y2='" << T + ph + 5 << "' stroke='#999'/>\n"
          << "<text x='" << x << "' y='" << T + ph + 22 << "' text-anchor='middle' fill='#111'>" << r.k << "</text>\n"
          << "<text x='" << x << "' y='" << T + ph + 40 << "' text-anchor='middle' fill='#777' font-size='11'>역 " << comma(r.stations) << "</text>\n";
    }
    o << "<line x1='" << L << "' x2='" << L + pw << "' y1='" << T + ph << "' y2='" << T + ph << "' stroke='#999'/>\n";
    o << "<text x='" << L + pw / 2 << "' y='" << T + ph + 68 << "' text-anchor='middle' fill='#333'>k (가로·세로 노선 수)</text>\n";
    for (auto& s : series) {
        o << "<polyline fill='none' stroke='" << s.color << "' stroke-width='2.5' points='";
        for (size_t i = 0; i < rows.size(); i++) o << X(rows[i].k) << "," << Y(s.y[i]) << " ";
        o << "'/>\n";
        for (size_t i = 0; i < rows.size(); i++)
            o << "<circle cx='" << X(rows[i].k) << "' cy='" << Y(s.y[i]) << "' r='4' fill='" << s.color << "'><title>" << s.name
              << ", k=" << rows[i].k << ": " << fmt(s.y[i]) << "</title></circle>\n";
        // 오른쪽 끝에 이름과 마지막 값
        o << "<text x='" << L + pw + 10 << "' y='" << Y(s.y.back()) + 4 << "' fill='" << s.color << "' font-weight='bold'>" << s.name
          << " " << fmt(s.y.back()) << "</text>\n";
    }
    o << "</svg>\n";
    ofstream f(path, ios::binary);
    f << o.str();
}

int main(int argc, char** argv) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif
    if (argc < 2) {
        fprintf(stderr, "usage: bench <실제 데이터 폴더> [질의 수=100] [k 목록=10,20,...,100] [출발 시각=18:00] [요일=weekday]\n");
        return 1;
    }
    int Q = argc > 2 ? atoi(argv[2]) : 100;
    vector<int> ks;
    {
        string list = argc > 3 ? argv[3] : "10,20,30,40,50,60,70,80,90,100";
        stringstream ss(list); string tok;
        while (getline(ss, tok, ',')) if (!tok.empty()) ks.push_back(atoi(tok.c_str()));
        sort(ks.begin(), ks.end());
    }
    string hhmm = argc > 4 ? argv[4] : "18:00";
    int depart = stoi(hhmm.substr(0, 2)) * 3600 + stoi(hhmm.substr(3, 2)) * 60;
    string dayname = argc > 5 ? argv[5] : "weekday";
    int day = day_of(dayname);
    if (Q < 1 || ks.empty() || ks.front() < 2) { fprintf(stderr, "질의 수 >= 1, k >= 2\n"); return 1; }

    Data R; R.load(argv[1]);
    printf("실험: k = ");
    for (size_t i = 0; i < ks.size(); i++) printf("%s%d", i ? "," : "", ks[i]);
    printf(" | k마다 무작위 질의 %d개 | %s %s 출발 | 점수 최소 경로\n\n", Q, dayname.c_str(), hhmm.c_str());
    printf("%5s %8s %8s %9s | %10s %10s %10s | %9s %9s | %8s\n", "k", "역", "노드", "준비(ms)", "다익스트라", "A*", "GA",
           "다익 탐색", "A* 탐색", "A* 일치");
    printf("%s\n", string(105, '-').c_str());

    vector<Row> rows;
    for (int k : ks) {
        Row row; row.k = k; row.queries = Q;
        SynConfig cfg; cfg.k = k;
        auto t0 = Clock::now();
        Data D = make_synthetic(R, cfg);   // 안에서 prepare_geo·prepare_landmarks까지 한다
        row.gen_ms = ms_since(t0);
        t0 = Clock::now();
        D.prepare_landmarks();             // 준비 시간만 따로 재려고 한 번 더 (결과는 같다)
        row.prep_ms = ms_since(t0);
        row.stations = D.by_name.size(); row.nodes = D.id.size();

        vector<string> names;
        for (auto& kv : D.by_name) names.push_back(kv.first);
        sort(names.begin(), names.end());
        mt19937 rng(12345u + k);
        double sum[3] = {0, 0, 0}, exp_sum[2] = {0, 0};
        for (int q = 0; q < Q; q++) {
            string a = names[rng() % names.size()], b;
            do b = names[rng() % names.size()]; while (b == a);

            Result rd, ra, rg;
            double td[3], ta[3];
            for (int rep = 0; rep < 3; rep++) {
                auto s = Clock::now(); rd = route_dijkstra(D, a, b, day, depart, false); td[rep] = ms_since(s);
                s = Clock::now(); ra = route_astar(D, a, b, day, depart, false); ta[rep] = ms_since(s);
            }
            sort(td, td + 3); sort(ta, ta + 3);
            auto s = Clock::now(); rg = route_ga(D, a, b, day, depart, false); double tg = ms_since(s);

            sum[0] += td[1]; sum[1] += ta[1]; sum[2] += tg;
            exp_sum[0] += rd.expanded; exp_sum[1] += ra.expanded;
            if (ra.found == rd.found && (!rd.found || same_score(ra.score, rd.score))) row.astar_match++;
        }
        for (int i = 0; i < 3; i++) row.ms[i] = sum[i] / Q;
        for (int i = 0; i < 2; i++) row.expanded[i] = exp_sum[i] / Q;
        rows.push_back(row);

        printf("%5d %8zu %8zu %9.1f | %8.3fms %8.3fms %8.2fms | %9.0f %9.0f | %4d/%d\n", k, row.stations, row.nodes,
               row.prep_ms, row.ms[0], row.ms[1], row.ms[2], row.expanded[0], row.expanded[1], row.astar_match, Q);
        fflush(stdout);
    }

    // CSV
    {
        ofstream f("bench_result.csv", ios::binary);
        f << "k,stations,nodes,landmark_prep_ms,queries,dijkstra_ms,astar_ms,ga_ms,dijkstra_expanded,astar_expanded,"
             "astar_match\n";
        for (auto& r : rows)
            f << r.k << "," << r.stations << "," << r.nodes << "," << r.prep_ms << "," << r.queries << "," << r.ms[0] << "," << r.ms[1]
              << "," << r.ms[2] << "," << r.expanded[0] << "," << r.expanded[1] << "," << r.astar_match << "\n";
    }

    // 그래프
    string dayko = day == WEEKDAY ? "평일" : day == SAT ? "토요일" : "일요일";
    string sub = "가상 격자 노선망, k마다 무작위 질의 " + to_string(Q) + "개 평균, " + dayko + " " + hhmm + " 출발";
    vector<Series> time_s = {{"다익스트라", "#6b7280", {}}, {"A*", "#2563eb", {}}, {"GA", "#ea580c", {}}};
    vector<Series> exp_s = {{"다익스트라", "#6b7280", {}}, {"A*", "#2563eb", {}}};
    for (auto& r : rows) {
        for (int i = 0; i < 3; i++) time_s[i].y.push_back(r.ms[i]);
        for (int i = 0; i < 2; i++) exp_s[i].y.push_back(r.expanded[i]);
    }
    write_svg("bench_time.svg", "노선망 크기에 따른 질의당 평균 계산 시간", sub, "계산 시간 (ms)", rows, time_s, true);
    write_svg("bench_expanded.svg", "노선망 크기에 따른 평균 탐색 수 (다익스트라 vs A*)", sub, "탐색한 상태 수", rows, exp_s, true);

    printf("\n저장: bench_result.csv, bench_time.svg, bench_expanded.svg (SVG는 브라우저로 열면 보인다)\n");
    printf("준비(ms) = 랜드마크 표를 만드는 시간(한 번만), 탐색 = 우선순위 큐에서 꺼내 펼친 상태 수\n");
    printf("A* 일치 = 다익스트라와 점수가 같은 질의 수\n");
    return 0;
}
