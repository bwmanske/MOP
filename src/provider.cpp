#include "coverage.h"
#include <winhttp.h>
#include <wincodec.h>
// The Windows SDK's C++17 projection includes the legacy coroutine header.
#define _SILENCE_EXPERIMENTAL_COROUTINE_DEPRECATION_WARNINGS
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>
#include <algorithm>
#include <memory>
#include <mutex>

namespace mop {
namespace {
using namespace winrt::Windows::Data::Json;
constexpr auto movies=L"api.themoviedb.org", television=L"api4.thetvdb.com";
Text encode(const Text& value) {
    Text result;
    constexpr auto hex=L"0123456789ABCDEF";
    for (unsigned char c:winrt::to_string(value)) {
        if (isalnum(c) && c<128) result+=wchar_t(c);
        else { result+=L'%'; result+=hex[c>>4]; result+=hex[c&15]; }
    }
    return result;
}
struct Handle {
    HINTERNET h;
    ~Handle(){ if (h) WinHttpCloseHandle(h); }
};
Response download(const Text& host,const Text& path,const Text& headers,const Text& body,std::string* image,
                  INTERNET_PORT port=INTERNET_DEFAULT_HTTPS_PORT,bool secure=true) {
    Handle session{WinHttpOpen(L"MOP/1.0",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,nullptr,nullptr,0)};
    if (!session.h || !WinHttpSetTimeouts(session.h,5000,5000,8000,10000)) return {};
    Handle conn{WinHttpConnect(session.h,host.c_str(),port,0)};
    if (!conn.h) return {};
    Handle req{WinHttpOpenRequest(conn.h,body.empty()?L"GET":L"POST",path.c_str(),nullptr,
                                  nullptr,nullptr,(secure?WINHTTP_FLAG_SECURE:0)|WINHTTP_FLAG_ESCAPE_DISABLE)};
    DWORD disabled=WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_COOKIES;
    if (!req.h || !WinHttpSetOption(req.h,WINHTTP_OPTION_DISABLE_FEATURE,&disabled,sizeof(disabled))) return {};
    auto bytes=winrt::to_string(body);
    DWORD n=DWORD(bytes.size());
    if (!WinHttpSendRequest(req.h,headers.c_str(),DWORD(headers.size()),n?bytes.data():nullptr,n,n,0) ||
        !WinHttpReceiveResponse(req.h,nullptr)) return {};
    DWORD status=0,size=sizeof(status);
    if (!WinHttpQueryHeaders(req.h,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,
                             nullptr,&status,&size,nullptr)) return {};
    DWORD retry=0;
    size=sizeof(retry);
    WinHttpQueryHeaders(req.h,WINHTTP_QUERY_RETRY_AFTER|WINHTTP_QUERY_FLAG_NUMBER,nullptr,&retry,&size,nullptr);
    if (status!=200) return {status,{},retry};
    std::string result;
    char data[16384];
    for (;;) {
        DWORD got=0;
        if (!WinHttpReadData(req.h,data,sizeof(data),&got)) return {};
        if (!got) break;
        if (result.size()+got>4*1024*1024) return {413,{},0};
        result.append(data,got);
    }
    if (image) { *image=std::move(result); return {status,{},0}; }
    return {status,Text(winrt::to_hstring(result)),0};
}
Response send(const Text& host,const Text& path,const Text& headers,const Text& body) {
    return download(host,path,headers,body,nullptr);
}
Text field(JsonObject const& o,const wchar_t* key) {
    if (!o.HasKey(key)) return {};
    auto v=o.GetNamedValue(key);
    if (v.ValueType()==JsonValueType::String) return Text(v.GetString()).substr(0,4096);
    if (v.ValueType()==JsonValueType::Number && v.GetNumber()>=0 && v.GetNumber()<1e12)
        return std::to_wstring(static_cast<long long>(v.GetNumber()));
    return {};
}
bool validId(const Text& s) {
    return !s.empty() && s.size()<=12 && s.find_first_not_of(L"0123456789")==Text::npos;
}
struct Failure { Text text; };
struct Client {
    Request transport;
    Text movieKey,tvKey,token;
    Wait wait;
    bool blocked[2]{};
    JsonObject fetch(bool tv,Text path,Text body={}) {
        if (blocked[tv]) throw Failure{L"Authentication paused. Correct the credential and restart."};
        if ((tv?tvKey:movieKey).empty()) throw Failure{tv?L"TheTVDB key missing":L"TMDB key missing"};
        Text headers=L"Accept: application/json\r\n";
        if (!body.empty()) headers+=L"Content-Type: application/json\r\n";
        else if (tv || movieKey.find(L'.')!=Text::npos) {
            const auto& secret=tv?token:movieKey;
            if (secret.empty() || secret.find_first_of(L"\r\n")!=Text::npos) throw Failure{L"Invalid authentication"};
            headers+=L"Authorization: Bearer "+secret+L"\r\n";
        } else path+=(path.find(L'?')==Text::npos?L"?api_key=":L"&api_key=")+encode(movieKey);
        for (unsigned i=0;i<4;++i) {
            if (!wait(0)) throw Failure{L"Lookup stopped"};
            auto r=transport(tv?television:movies,path,headers,body);
            if (r.status==200) return JsonObject::Parse(r.body);
            if (r.status==404) throw Failure{L"No matching provider record"};
            if (r.status==401 || r.status==403) {
                blocked[tv]=true;
                throw Failure{L"Authentication failed. Correct the credential and restart."};
            }
            if (i==3 || (r.status && r.status!=429 && r.status!=408 && r.status<500) ||
                !wait(std::max(r.retryAfter,1u<<i))) break;
        }
        throw Failure{L"Provider unavailable. Retry pending."};
    }
    void login() {
        if (!token.empty()) return;
        JsonObject auth;
        auth.SetNamedValue(L"apikey",JsonValue::CreateStringValue(tvKey));
        token=field(fetch(true,L"/v4/login",Text(auth.Stringify())).GetNamedObject(L"data"),L"token");
        if (token.empty()) throw Failure{L"TheTVDB login failed"};
    }
    std::map<Text,int> totals;
    void episodeList(Candidate& c,const Evidence& e) {
        if (e.season==0 && e.episodes.empty() && !e.episodeTitle.empty()) {
            // Disc numbering is not authoritative. Offer the official specials
            // for review without marking any one of them as a match.
            auto page=fetch(true,L"/v4/series/"+c.id+L"/episodes/official?page=0&season=0");
            auto list=page.GetNamedObject(L"data").GetNamedArray(L"episodes");
            for (unsigned i=0;i<list.Size();++i) {
                auto ep=list.GetObjectAt(i);
                auto n=field(ep,L"number"),name=field(ep,L"name");
                if (field(ep,L"seasonNumber")!=L"0" || !validId(n) || name.empty() ||
                    (!field(ep,L"seriesId").empty() && field(ep,L"seriesId")!=c.id)) continue;
                c.episodes+=L"S00E"+n+L" "+name+L"\r\n";
            }
            if (!c.episodes.empty()) c.episodes=L"Specials for review (first page)\r\n"+c.episodes;
            return;
        }
        if (e.ambiguous || e.episodes.empty()) return;
        for (int n:e.episodes) {
            auto season=std::to_wstring(e.season),number=std::to_wstring(n);
            auto page=fetch(true,L"/v4/series/"+c.id+L"/episodes/official?page=0&season="+season+
                            L"&episodeNumber="+number).GetNamedObject(L"data");
            auto list=page.GetNamedArray(L"episodes");
            if (list.Size()!=1) return;
            auto ep=list.GetObjectAt(0);
            if (field(ep,L"seasonNumber")!=season || field(ep,L"number")!=number ||
                (!field(ep,L"seriesId").empty() && field(ep,L"seriesId")!=c.id)) return;
            auto name=field(ep,L"name"),id=field(ep,L"id");
            if (validId(id)) {
                try {
                    auto eng=fetch(true,L"/v4/episodes/"+id+L"/translations/eng").GetNamedObject(L"data");
                    auto translated=field(eng,L"name");
                    if (!translated.empty()) name=translated;
                } catch (const Failure& error) {
                    if (error.text!=L"No matching provider record") throw;
                }
            }
            if (name.empty()) return;
            if (!c.episodes.empty()) c.episodes+=L"   /   ";
            c.episodes+=L"E"+number+L" "+name+L" ("+field(ep,L"aired").substr(0,4)+L")";
        }
        c.complete=true;
        if (!e.season) return;
        auto key=L"/v4/series/"+c.id+L"/episodes/official?page=0&season="+std::to_wstring(e.season);
        if (!totals.count(key)) {
            try {
                auto page=fetch(true,key);
                auto links=page.GetNamedObject(L"links",nullptr);
                if (links) {
                    auto total=field(links,L"total_items");
                    if (validId(total) && total.size()<=5) totals[key]=std::stoi(total);
                }
            } catch (const Failure& f) {
                if (f.text!=L"No matching provider record") throw;
            }
        }
        c.seasonTotal=totals[key];
    }
    Matches search(const Lookup& q) {
        Matches out;
        try {
            bool tv=q.evidence.tv();
            if (q.testConnection) {
                if (tv) { login(); fetch(true,L"/v4/series?page=0"); }
                else fetch(false,L"/3/configuration");
                return out;
            }
            if (q.id.empty() && q.query.empty()) throw Failure{L"Enter a title or provider ID"};
            if ((!q.id.empty() && !validId(q.id)) || q.query.find_first_of(L"/\\:\r\n")!=Text::npos ||
                (!q.year.empty() && !validId(q.year))) throw Failure{L"Invalid metadata query"};
            if (tv) login();
            JsonArray list;
            if (q.id.empty()) {
                auto url=tv?L"/v4/search?type=series&limit=5&query="+encode(q.query):
                    L"/3/search/movie?language=en-US&query="+encode(q.query);
                if (!q.year.empty()) url+=L"&year="+q.year;
                list=fetch(tv,url).GetNamedArray(tv?L"data":L"results");
            } else {
                auto obj=fetch(tv,tv?L"/v4/series/"+q.id:L"/3/movie/"+q.id+L"?language=en-US");
                list.Append(tv?obj.GetNamedObject(L"data"):obj);
            }
            for (unsigned i=0;i<list.Size() && out.items.size()<5;++i) {
                auto o=list.GetObjectAt(i);
                Candidate c;
                c.provider=tv?L"TheTVDB":L"TMDB";
                c.id=field(o,tv && q.id.empty()?L"tvdb_id":L"id");
                if (!validId(c.id) || (!q.id.empty() && q.id!=c.id)) continue;
                c.title=field(o,tv?L"name":L"title");
                c.alias=field(o,L"original_title");
                c.year=field(o,tv?(q.id.empty()?L"year":L"firstAired"):L"release_date").substr(0,4);
                c.synopsis=field(o,L"overview");
                c.poster=field(o,tv?(q.id.empty()?L"image_url":L"image"):L"poster_path");
                if (tv) {
                    auto translations=o.GetNamedObject(L"translations",nullptr);
                    Text english=translations?field(translations,L"eng"):Text{};
                    if (!q.id.empty()) {
                        try {
                            auto tr=fetch(true,L"/v4/series/"+q.id+L"/translations/eng").GetNamedObject(L"data");
                            english=field(tr,L"name");
                            if (!field(tr,L"overview").empty()) c.synopsis=field(tr,L"overview");
                        } catch (const Failure& error) {
                            if (error.text!=L"No matching provider record") throw;
                        }
                    }
                    if (!english.empty()) { c.alias=c.title; c.title=english; }
                    auto aliases=o.GetNamedArray(L"aliases",nullptr);
                    if (aliases) for (auto a:aliases)
                        if (a.ValueType()==JsonValueType::String && !_wcsicmp(a.GetString().c_str(),q.query.c_str()))
                            c.alias=q.query;
                    try { episodeList(c,q.evidence); }
                    catch (const Failure& error) {
                        if (error.text!=L"No matching provider record") out.error=error.text;
                    }
                }
                if (!c.title.empty()) out.items.push_back(std::move(c));
                if (!out.error.empty()) break;
            }
        } catch (const Failure& error) { out.error=error.text; }
        catch (...) { out.error=L"Provider returned an invalid response"; }
        return out;
    }
};
Text credential(const wchar_t* key) {
    auto n=GetEnvironmentVariableW(key,nullptr,0);
    if (!n || n>8192) return {};
    Text value(n,0);
    auto size=GetEnvironmentVariableW(key,value.data(),n);
    if (!size || size>=n) return {};
    value.resize(size);
    return value;
}
}
Provider metadataProvider(Request request,Text movieKey,Text tvKey,Wait wait) {
    auto client=std::make_shared<Client>(Client{std::move(request),std::move(movieKey),std::move(tvKey),{},std::move(wait),{}});
    return [client](const Lookup& q){return client->search(q);};
}
Provider onlineProvider(Wait wait) {
    return metadataProvider(send,credential(L"TMDB_API_KEY"),credential(L"TVDB_API_KEY"),std::move(wait));
}
PlexGet plexSession(PlexGet transport) {
    auto blocked=std::make_shared<std::atomic<bool>>(false);
    return [blocked,transport=std::move(transport)](const Text& path) {
        if (*blocked) return Response{401,{}};
        auto r=transport(path);
        if (r.status==401 || r.status==403) *blocked=true;
        return r;
    };
}
PlexGet plexConnection() {
    auto url=credential(L"PLEX_URL"),token=credential(L"PLEX_TOKEN");
    if (url.empty() || token.empty() || token.find_first_of(L"\r\n")!=Text::npos) return {};
    URL_COMPONENTS u{};
    u.dwStructSize=sizeof(u);
    u.dwHostNameLength=u.dwUserNameLength=u.dwPasswordLength=u.dwUrlPathLength=u.dwExtraInfoLength=DWORD(-1);
    if (!WinHttpCrackUrl(url.c_str(),0,0,&u) || !u.dwHostNameLength || u.dwUserNameLength ||
        u.dwPasswordLength || u.dwExtraInfoLength || u.dwUrlPathLength>1) return {};
    Text host(u.lpszHostName,u.dwHostNameLength);
    bool secure=u.nScheme==INTERNET_SCHEME_HTTPS;
    if (!secure && !(u.nScheme==INTERNET_SCHEME_HTTP &&
        (host==L"localhost" || host==L"127.0.0.1" || host==L"::1"))) return {};
    // Preserve authentication suspension between lookups and refresh requests.
    static std::mutex mutex;
    static Text previousUrl,previousToken;
    static PlexGet session;
    std::lock_guard<std::mutex> lock(mutex);
    if (session && url==previousUrl && token==previousToken) return session;
    previousUrl=url;previousToken=token;
    session=plexSession([host,secure,port=u.nPort,token](const Text& path) {
        if (path.rfind(L"/library/sections",0)!=0) return Response{};
        return download(host,path,L"Accept: application/json\r\nX-Plex-Client-Identifier: MOP-Windows\r\nX-Plex-Token: "+token+
                        L"\r\n",{},nullptr,port,secure);
    });
    return session;
}
Text PlexSnapshot::message() const {
    switch (status) {
    case PlexStatus::Credentials: return L"Check Plex credentials and server URL. Use HTTPS or loopback HTTP.";
    case PlexStatus::Stopped: return L"Plex check stopped";
    case PlexStatus::Authentication: return L"Plex authentication paused. Correct credentials and restart.";
    case PlexStatus::Unavailable: return L"Plex unavailable. Verification deferred.";
    case PlexStatus::Incomplete: return L"Incomplete Plex library list";
    case PlexStatus::Section: return L"Invalid Plex section";
    case PlexStatus::Page: return L"Incomplete Plex page";
    case PlexStatus::Numbering: return L"Unresolved Plex episode numbering";
    case PlexStatus::Series: return L"Invalid Plex series key";
    case PlexStatus::Media: return L"Plex media details unavailable";
    case PlexStatus::Parts: return L"Missing Plex file information";
    case PlexStatus::Path: return L"Invalid Plex file path";
    case PlexStatus::NoLibraries: return L"No accessible Plex movie or TV libraries";
    case PlexStatus::Connected: return L"Plex connected";
    case PlexStatus::Checked: return L"Plex checked";
    case PlexStatus::Local: return L"Local inventory only";
    case PlexStatus::Invalid: return L"Invalid Plex response. Verification deferred.";
    }
    return L"Plex verification deferred.";
}
PlexSnapshot readPlex(const PlexGet& get,const Canceled& stop,bool test,const Wait& wait) {
    PlexSnapshot result;
    if (!get) {
        result.status=PlexStatus::Credentials;
        return result;
    }
    try {
        auto fetch=[&](const Text& path) {
            for (unsigned attempt=0;attempt<4;++attempt) {
                if (stop && stop()) throw PlexStatus::Stopped;
                auto r=get(path);
                if (r.status==200) return JsonObject::Parse(r.body).GetNamedObject(L"MediaContainer");
                if (r.status==401 || r.status==403)
                    throw PlexStatus::Authentication;
                if (attempt==3 || (r.status && r.status!=408 && r.status!=429 && r.status<500)) break;
                auto delay=std::max(1u<<attempt,r.retryAfter);
                if (wait) {
                    if (!wait(delay)) throw PlexStatus::Stopped;
                } else {
                    auto until=GetTickCount64()+1000ULL*delay;
                    while (GetTickCount64()<until) {
                        if (stop && stop()) throw PlexStatus::Stopped;
                        Sleep(100);
                    }
                }
            }
            throw PlexStatus::Unavailable;
        };
        auto sections=fetch(L"/library/sections");
        auto list=sections.GetNamedArray(L"Directory",nullptr);
        if (!list || sections.GetNamedNumber(L"size")!=list.Size()) throw PlexStatus::Incomplete;
        for (auto entry:list) {
            auto item=entry.GetObject();
            auto type=field(item,L"type"),id=field(item,L"key");
            if (type!=L"movie" && type!=L"show") continue;
            if (!validId(id) || !result.sections.insert(id).second) throw PlexStatus::Section;
            if (type==L"movie") result.movies=true;
            else result.shows=true;
            if (test) continue;
            std::map<Text,Text> shows;
            auto load=[&](int kind) {
                int offset=0,total=-1;
                for (;;) {
                    auto data=fetch(L"/library/sections/"+id+L"/all?type="+std::to_wstring(kind)+
                        L"&includeGuids=1&X-Plex-Container-Size=100&X-Plex-Container-Start="+std::to_wstring(offset));
                    auto records=data.GetNamedArray(L"Metadata",nullptr);
                    int count=records?int(records.Size()):0;
                    auto size=data.GetNamedNumber(L"totalSize");
                    if (size<0 || size>10000000 || size!=int(size) || (total>=0 && size!=total) ||
                        data.GetNamedNumber(L"offset",0)!=offset || data.GetNamedNumber(L"size")!=count ||
                        count+offset>size || (!count && offset<size)) throw PlexStatus::Page;
                    total=int(size);
                    for (int i=0;i<count;++i) {
                        if (stop && stop()) throw PlexStatus::Stopped;
                        auto m=records.GetObjectAt(i);
                        PlexPart p;
                        p.section=id;
                        p.title=field(m,kind==4?L"grandparentTitle":L"title");
                        p.edition=field(m,L"editionTitle");
                        if (kind==4) {
                            auto season=field(m,L"parentIndex"),episode=field(m,L"index");
                            if (!validId(season) || !validId(episode) || season.size()>4 || episode.size()>5)
                                throw PlexStatus::Numbering;
                            p.season=std::stoi(season); p.episode=std::stoi(episode);
                            p.id=shows[field(m,L"grandparentRatingKey")];
                        } else {
                            auto ids=m.GetNamedArray(L"Guid",nullptr);
                            Text prefix=kind==1?L"tmdb://":L"tvdb://";
                            if (ids) for (auto g:ids) {
                                auto guid=field(g.GetObject(),L"id");
                                if (guid.rfind(prefix,0)==0 && validId(guid.substr(prefix.size()))) p.id=guid.substr(prefix.size());
                            }
                            if (kind==2) {
                                auto key=field(m,L"ratingKey");
                                if (!validId(key)) throw PlexStatus::Series;
                                shows[key]=p.id; continue;
                            }
                        }
                        auto media=m.GetNamedArray(L"Media");
                        if (!media.Size()) throw PlexStatus::Media;
                        for (auto version:media) {
                            auto parts=version.GetObject().GetNamedArray(L"Part");
                            if (!parts.Size()) throw PlexStatus::Parts;
                            for (auto part:parts) {
                                p.path=Text(part.GetObject().GetNamedString(L"file"));
                                if (p.path.empty() || p.path.find(L'\0')!=Text::npos) throw PlexStatus::Path;
                                result.parts.push_back(p);
                            }
                        }
                    }
                    offset+=count;
                    if (offset==total) break;
                }
            };
            if (type==L"show") { load(2);load(4); }
            else load(1);
        }
        if (result.sections.empty()) throw PlexStatus::NoLibraries;
        result.complete=true;
        result.status=test?PlexStatus::Connected:PlexStatus::Checked;
    } catch (PlexStatus status) { result.status=status; }
    catch (...) { result.status=PlexStatus::Invalid; }
    if (!result.complete) { result.parts.clear();result.sections.clear(); }
    return result;
}
bool refreshPlex(const PlexGet& get,const PlexSnapshot& data,bool dry,bool manual,const Canceled& cancel) {
    if (!get || !data.complete || data.sections.empty() || dry!=manual) return false;
    for (auto& id:data.sections) {
        if (!validId(id) || (cancel && cancel())) return false;
        auto response=get(L"/library/sections/"+id+L"/refresh");
        if (response.status<200 || response.status>=300) return false;
    }
    return true;
}
Text posterPath(const Candidate& item) {
    Text path=item.poster;
    if (item.provider==L"TheTVDB") {
        const Text origin=L"https://artworks.thetvdb.com";
        if (path.find(origin+L"/")!=0) return {};
        path.erase(0,origin.size());
    } else if (item.provider==L"TMDB") {
        if (path.find(L'/',1)!=Text::npos) return {};
    } else return {};
    if (path.empty() || path.size()>512 || path.front()!=L'/' || path.find(L"..")!=Text::npos ||
        path.find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/_.-")!=Text::npos)
        return {};
    return item.provider==L"TMDB"?L"/t/p/w185"+path:path;
}
std::vector<unsigned char> posterPixels(const Candidate& item) {
    auto path=posterPath(item);
    if (path.empty()) return {};
    std::string bytes;
    auto host=item.provider==L"TMDB"?L"image.tmdb.org":L"artworks.thetvdb.com";
    if (download(host,path,L"",L"",&bytes).status!=200 || bytes.empty()) return {};
    winrt::com_ptr<IWICImagingFactory> factory;
    winrt::com_ptr<IWICStream> stream;
    winrt::com_ptr<IWICBitmapDecoder> decoder;
    winrt::com_ptr<IWICBitmapFrameDecode> frame;
    winrt::com_ptr<IWICBitmapScaler> scaled;
    winrt::com_ptr<IWICFormatConverter> converter;
    UINT width=0,height=0;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(factory.put()))) ||
        FAILED(factory->CreateStream(stream.put())) ||
        FAILED(stream->InitializeFromMemory(reinterpret_cast<BYTE*>(bytes.data()),DWORD(bytes.size()))) ||
        FAILED(factory->CreateDecoderFromStream(stream.get(),nullptr,WICDecodeMetadataCacheOnDemand,decoder.put())) ||
        FAILED(decoder->GetFrame(0,frame.put())) || FAILED(frame->GetSize(&width,&height)) ||
        !width || !height || width>5000 || height>7000 || FAILED(factory->CreateBitmapScaler(scaled.put())) ||
        FAILED(scaled->Initialize(frame.get(),120,180,WICBitmapInterpolationModeFant)) ||
        FAILED(factory->CreateFormatConverter(converter.put())) ||
        FAILED(converter->Initialize(scaled.get(),GUID_WICPixelFormat32bppBGR,WICBitmapDitherTypeNone,
                                     nullptr,0,WICBitmapPaletteTypeCustom))) return {};
    std::vector<unsigned char> pixels(120*180*4);
    if (FAILED(converter->CopyPixels(nullptr,480,UINT(pixels.size()),pixels.data()))) return {};
    return pixels;
}
}
