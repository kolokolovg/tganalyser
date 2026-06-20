CREATE TABLE IF NOT EXISTS schema_migrations (
    version INTEGER PRIMARY KEY,
    applied_at TIMESTAMP DEFAULT NOW()
);

CREATE TABLE IF NOT EXISTS chats (
    id BIGINT PRIMARY KEY,
    title TEXT,
    type TEXT,
    is_forum BOOLEAN,
    updated_at TIMESTAMP DEFAULT NOW()
);

CREATE TABLE IF NOT EXISTS participants (
    user_id BIGINT NOT NULL,
    chat_id BIGINT NOT NULL,
    is_bot BOOLEAN,
    is_deleted BOOLEAN,
    first_name TEXT,
    last_name TEXT,
    username TEXT,
    joined_date BIGINT,
    last_message_date BIGINT,
    message_count INTEGER DEFAULT 0,
    left_at TIMESTAMP,
    updated_at TIMESTAMP DEFAULT NOW(),
    PRIMARY KEY (chat_id, user_id)
);

CREATE TABLE IF NOT EXISTS messages (
    id UUID PRIMARY KEY,
    chat_id BIGINT NOT NULL,
    message_id BIGINT NOT NULL,
    message_thread_id BIGINT,
    sender_user_id BIGINT,
    date BIGINT NOT NULL,
    media_type TEXT,
    UNIQUE(chat_id, message_id)
);

CREATE TABLE IF NOT EXISTS chat_fetch_state (
    chat_id BIGINT NOT NULL,
    message_thread_id BIGINT NOT NULL DEFAULT 0,
    min_message_id BIGINT,
    max_message_id BIGINT,
    min_date BIGINT,
    max_date BIGINT,
    message_count INTEGER DEFAULT 0,
    updated_at TIMESTAMP DEFAULT NOW(),
    PRIMARY KEY (chat_id, message_thread_id)
);
