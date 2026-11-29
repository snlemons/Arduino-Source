/*  Server Socket (Windows)
 *
 *  From: https://github.com/PokemonAutomation/
 *
 *  The WinSocket backend of the per-connection AbstractServerSocket.
 *
 *  One worker thread (from the thread pool) runs the accept loop for the
 *  whole lifetime of the server, and one worker thread per accepted
 *  connection. It serves up to "max_connections" connections at once (one
 *  by default) and rejects clients beyond that. Each accepted client becomes a
 *  ServerSocketConnection_WinSocket object, which owns the socket's I/O
 *  (send()/close()) and outlives the server as an inert object.
 *
 */

#ifndef PokemonAutomation_ServerSocket_WinSocket_H
#define PokemonAutomation_ServerSocket_WinSocket_H

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include <winsock2.h>
#include "Common/Cpp/Concurrency/AsyncTask.h"
#include "Common/Cpp/Concurrency/ConditionVariable.h"
#include "Common/Cpp/Concurrency/Mutex.h"
#include "AbstractServerSocket.h"

namespace PokemonAutomation{


class ThreadPool;
class ServerSocket_WinSocket;


class ServerSocketConnection_WinSocket final : public AbstractServerSocketConnection{
public:
    virtual bool is_open() const override{
        return m_open.load(std::memory_order_relaxed);
    }

    virtual size_t send(
        const void* data,
        size_t bytes,
        std::chrono::milliseconds timeout
    ) override;

    virtual void close() override;


private:
    friend class ServerSocket_WinSocket;

    //  Backend internals: the server and this connection's own thread
    //  only.

    //  Constructed by the server on accept, with the accepted socket.
    ServerSocketConnection_WinSocket(ServerSocket_WinSocket& server, SOCKET client_socket)
        : m_server(&server)
        , m_client(client_socket)
    {}

    //  The connection's own thread (dispatched by the server's accept
    //  loop via start_thread()): reports the connection to the listeners,
    //  reads until the peer or the application closes it, and hands the
    //  state back. The server's bookkeeping (m_connections/m_state) is
    //  reached through the server's report_*()/release_connection()
    //  methods, which find this connection in m_connections, so this
    //  method only ever references "this" - which is safe, because the
    //  server drops its m_connections reference only after it has joined
    //  this thread.
    void thread_loop();

    //  Dispatches the thread. The server calls this exactly once, right
    //  after it has published the connection in m_connections (which is what
    //  keeps the object alive while thread_loop() runs). Defined in the
    //  .cpp: it needs the complete ThreadPool type.
    void start_thread(ThreadPool& thread_pool);
    //  Joins the thread. The server calls this before it drops its
    //  m_connections reference - to reap the connection or to tear down -
    //  because that is what keeps the object alive while thread_loop() runs.
    void wait_thread(){
        m_thread.wait_and_ignore_exceptions();
    }

    //  Marks the connection closed without touching the socket. The
    //  server calls this when the connection thread could not be
    //  started, so is_open()/send() report the death.
    void mark_closed(){
        m_open.store(false, std::memory_order_release);
    }

    //  Takes ownership of the accepted socket, returning it, or
    //  INVALID_SOCKET if it has already been taken. The socket is
    //  handed off exactly once - by close() (which then shuts it down,
    //  leaving the transport to close it) or by the transport/
    //  accept-loop paths (which close it straight away). This matters
    //  because the system reuses closed handles immediately: once the
    //  transport has exited and closed its socket, a stale ::shutdown()
    //  or ::closesocket() on the same handle would act on whatever
    //  connection now owns it, not on this one.
    SOCKET take_fd(){
        return m_client.exchange(INVALID_SOCKET, std::memory_order_acq_rel);
    }

    //  The owning server. Dereferenced only from thread_loop(), which the
    //  server's close_and_wait() has joined before the server is
    //  destroyed, so it can never be used after the server's death.
    ServerSocket_WinSocket* m_server;

    //  The accepted socket; INVALID_SOCKET once take_fd() has handed it
    //  off.
    std::atomic<SOCKET> m_client;
    //  The task running thread_loop() (empty if the dispatch failed). It
    //  lives in the connection rather than the server, so the server's
    //  only handle to the connection is its m_connections entry.
    AsyncTask m_thread;
    std::atomic<bool> m_open{true};
    std::atomic<bool> m_close_requested{false};
    //  Serializes logical sends: two concurrent send() calls must not
    //  interleave their bytes on the wire. close()/mark_closed() do not
    //  take it, so a slow send can never block the close.
    Mutex m_send_lock;
    //  Counted among the server's open connections: set on accept, cleared
    //  by release_connection(). Guarded by the server's m_lock.
    bool m_counted = false;
};



class ServerSocket_WinSocket final : public AbstractServerSocket{
public:

    //  "max_connections" connections are served at once; a client that
    //  connects while that many are open is rejected. With the default of
    //  1, one connection is served at a time.
    ServerSocket_WinSocket(ThreadPool& thread_pool, size_t max_connections = 1);

    virtual ~ServerSocket_WinSocket(){
        close_and_wait();
    }

    virtual void start(const std::string& address, uint16_t port) override;

    //  With several connections, the most recently accepted one.
    virtual ConnectionPtr active_connection() override{
        std::lock_guard<Mutex> lg(m_lock);
        return m_connections.empty() ? ConnectionPtr() : m_connections.back();
    }


private:
    static void ensure_wsa_started();

    //  Stops the server: it stops accepting new connections, closes every
    //  connection, and returns the server to State::NOT_RUNNING so
    //  the object is fully torn down. It blocks until the worker threads
    //  have exited, so it is private and only called by the destructor.
    void close_and_wait() noexcept;

    void accept_thread_loop(std::string address, uint16_t port);

    //  Called from a connection's thread (its thread_loop()); the
    //  connection does the I/O, the server does the listener dispatch
    //  and the state bookkeeping. They look "self" up in m_connections
    //  (where it stays for the whole life of its thread).
    void report_connect(ServerSocketConnection_WinSocket* self);
    void report_receive(ServerSocketConnection_WinSocket* self, const void* data, size_t bytes);
    void report_disconnect(ServerSocketConnection_WinSocket* self, const std::string& error);
    //  "self"'s entry in m_connections, or nullptr.
    ConnectionPtr find_connection(ServerSocketConnection_WinSocket* self);
    //  If "self" still counts as open, stop counting it, which frees its
    //  place for a new client. Called by the connection thread at exit,
    //  and by close() before the close becomes visible to the peer - a
    //  client reconnecting after it observes the close must not be
    //  rejected by a state that is still winding down. No-op otherwise.
    //  The m_connections entry is kept either way: it anchors the
    //  connection's lifetime while its thread runs, and the server drops
    //  it only after it has joined that thread.
    void release_connection(ServerSocketConnection_WinSocket* self);

    //  A start attempt failed (or the server was torn down while the task
    //  was still starting up): mark the task dead so that a retrying
    //  start() may dispatch a new one, and report the result to the
    //  listeners.
    void listen_failed(const std::string& error);


private:
    friend class ServerSocketConnection_WinSocket;

    //  The backend's internal state machine; not part of the application
    //  API (the listeners and active_connection() are the observables).
    //  CONNECTED: m_max_connections connections are open, so new clients
    //  are rejected.
    enum class State{
        NOT_RUNNING,
        LISTENING,
        CONNECTED,
        DESTRUCTING,
    };
    std::atomic<State> m_state{State::NOT_RUNNING};

    ThreadPool& m_thread_pool;
    Mutex m_lock;
    ConditionVariable m_cv;
    //  "m_starting" covers the window between start() claiming the start
    //  and the task being published in m_accept_thread; "m_task_alive"
    //  covers the task's whole life (until it fails, or
    //  "close_and_wait()" joins it). While either is set, start() is a
    //  no-op - so there is never more than one live start task, and a
    //  task that is finally scheduled can only be stale in the sense
    //  that "close_and_wait()" won the race (checked against the state
    //  when it publishes).
    //  m_starting also serializes the writers of m_accept_thread: start()
    //  touches it only inside its m_starting window, and
    //  close_and_wait() waits for "!m_starting" before moving it out.
    bool m_starting = false;
    bool m_task_alive = false;
    int m_closing = 0;

    SOCKET m_listen = INVALID_SOCKET;

    const size_t m_max_connections;
    //  The connections whose threads may still be running: the open ones,
    //  and closed ones whose threads have not been joined yet. The server
    //  keeps its reference until it has joined a connection's thread;
    //  listeners keep their own, so a connection object outlives the
    //  server (inert).
    std::vector<ConnectionPtr> m_connections;
    //  The number of entries in m_connections that are still counted as
    //  open (m_counted).
    size_t m_open_connections = 0;

    //  The start() task: the one live task plus, after a failed attempt,
    //  that attempt's finished task until the next start() replaces it.
    //  start() is a no-op while a task is alive, so a replaced task has
    //  already exited (its join at replacement is instant); the live one
    //  is joined by close_and_wait().
    AsyncTask m_accept_thread;
};



}
#endif
