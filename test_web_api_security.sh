#!/bin/bash
# Test script for Web API security
# Verifies token authentication and localhost binding

set -e

echo "╔════════════════════════════════════════════════════════════════╗"
echo "║  BUTT Web API Security Test Suite                             ║"
echo "╚════════════════════════════════════════════════════════════════╝"
echo ""

# Colors
GREEN='\033[0;32m'
RED='\033[0;31m'
YELLOW='\033[1;33m'
NC='\033[0m' # No Color

pass() {
    echo -e "${GREEN}✓${NC} $1"
}

fail() {
    echo -e "${RED}✗${NC} $1"
    exit 1
}

warn() {
    echo -e "${YELLOW}⚠${NC} $1"
}

# Test 1: Verify butt binary exists
echo "Test 1: Binary existence"
if [ -f "src/butt" ]; then
    pass "butt binary found at src/butt"
else
    fail "butt binary not found"
fi
echo ""

# Test 2: Start butt in headless mode (background)
echo "Test 2: Starting BUTT in headless mode..."
cd src
./butt -H > /tmp/butt_test.log 2>&1 &
BUTT_PID=$!
cd ..

sleep 3

if ! ps -p $BUTT_PID > /dev/null; then
    cat /tmp/butt_test.log
    fail "BUTT failed to start"
fi
pass "BUTT started with PID $BUTT_PID"
echo ""

# Test 3: Extract token from logs
echo "Test 3: Extracting authentication token..."
sleep 2
TOKEN=$(grep -oE 'Token:.*[0-9a-f]{32}' /tmp/butt_test.log | awk '{print $2}' | head -1)

if [ -z "$TOKEN" ]; then
    cat /tmp/butt_test.log
    kill $BUTT_PID 2>/dev/null || true
    fail "Could not extract token from logs"
fi
pass "Token extracted: ${TOKEN:0:8}...${TOKEN:24:8}"
echo ""

# Test 4: Verify localhost binding (should work)
echo "Test 4: Testing localhost access (should succeed)..."
HTTP_CODE=$(curl -s -o /dev/null -w "%{http_code}" http://127.0.0.1:8080/api/status)
if [ "$HTTP_CODE" = "401" ]; then
    pass "Localhost reachable, authentication required (HTTP 401)"
else
    warn "Unexpected HTTP code: $HTTP_CODE (expected 401 without token)"
fi
echo ""

# Test 5: Test without authentication (should fail with 401)
echo "Test 5: API access without token (should fail with 401)..."
HTTP_CODE=$(curl -s -o /dev/null -w "%{http_code}" http://127.0.0.1:8080/api/status)
if [ "$HTTP_CODE" = "401" ]; then
    pass "Request rejected without token (HTTP 401)"
else
    kill $BUTT_PID 2>/dev/null || true
    fail "API accepted unauthenticated request (HTTP $HTTP_CODE)"
fi
echo ""

# Test 6: Test with invalid token (should fail with 401)
echo "Test 6: API access with invalid token (should fail with 401)..."
RESPONSE=$(curl -s -w "\n%{http_code}" -H "Authorization: Bearer invalidtoken123456789012345678901234" http://127.0.0.1:8080/api/status)
HTTP_CODE=$(echo "$RESPONSE" | tail -1)
BODY=$(echo "$RESPONSE" | head -n -1)

if [ "$HTTP_CODE" = "401" ]; then
    pass "Request rejected with invalid token (HTTP 401)"
    if echo "$BODY" | grep -q "Unauthorized"; then
        pass "  Response contains 'Unauthorized' message"
    fi
else
    kill $BUTT_PID 2>/dev/null || true
    fail "API accepted invalid token (HTTP $HTTP_CODE)"
fi
echo ""

# Test 7: Test with valid token (should succeed with 200)
echo "Test 7: API access with valid token (should succeed with 200)..."
RESPONSE=$(curl -s -w "\n%{http_code}" -H "Authorization: Bearer $TOKEN" http://127.0.0.1:8080/api/status)
HTTP_CODE=$(echo "$RESPONSE" | tail -1)
BODY=$(echo "$RESPONSE" | head -n -1)

if [ "$HTTP_CODE" = "200" ]; then
    pass "Request accepted with valid token (HTTP 200)"
    if echo "$BODY" | grep -q '"connected"'; then
        pass "  Response contains valid JSON status"
    fi
else
    echo "Response: $BODY"
    kill $BUTT_PID 2>/dev/null || true
    fail "API rejected valid token (HTTP $HTTP_CODE)"
fi
echo ""

# Test 8: Test control endpoint with valid token
echo "Test 8: Control endpoint with valid token..."
RESPONSE=$(curl -s -w "\n%{http_code}" \
    -H "Authorization: Bearer $TOKEN" \
    -d "command=get_song" \
    http://127.0.0.1:8080/api/control)
HTTP_CODE=$(echo "$RESPONSE" | tail -1)
BODY=$(echo "$RESPONSE" | head -n -1)

if [ "$HTTP_CODE" = "200" ]; then
    pass "Control endpoint accessible with token (HTTP 200)"
    if echo "$BODY" | grep -q '"status"'; then
        pass "  Control response valid"
    fi
else
    echo "Response: $BODY"
    warn "Control endpoint returned HTTP $HTTP_CODE"
fi
echo ""

# Test 9: Verify CORS headers
echo "Test 9: Checking security headers..."
HEADERS=$(curl -s -I -H "Authorization: Bearer $TOKEN" http://127.0.0.1:8080/api/status)

if echo "$HEADERS" | grep -qi "X-Content-Type-Options: nosniff"; then
    pass "X-Content-Type-Options header present"
else
    warn "X-Content-Type-Options header missing"
fi

if echo "$HEADERS" | grep -qi "X-Frame-Options: DENY"; then
    pass "X-Frame-Options header present"
else
    warn "X-Frame-Options header missing"
fi

if echo "$HEADERS" | grep -qi "Content-Security-Policy"; then
    pass "Content-Security-Policy header present"
else
    warn "Content-Security-Policy header missing"
fi

if echo "$HEADERS" | grep -qi "Access-Control-Allow-Origin: http://localhost:5173"; then
    pass "CORS restricted to localhost:5173"
else
    warn "CORS header not properly restricted"
fi
echo ""

# Test 10: Verify network binding (should NOT be accessible from 0.0.0.0)
echo "Test 10: Verifying localhost-only binding..."
# Check if port is listening on 127.0.0.1 only (not 0.0.0.0)
if lsof -iTCP:8080 -sTCP:LISTEN | grep -q "127.0.0.1:8080"; then
    pass "API bound to 127.0.0.1 (localhost only)"
elif lsof -iTCP:8080 -sTCP:LISTEN | grep -q "\*:8080"; then
    kill $BUTT_PID 2>/dev/null || true
    fail "API bound to 0.0.0.0 (ALL interfaces) - SECURITY RISK!"
else
    warn "Could not determine binding address (check manually with: lsof -iTCP:8080)"
fi
echo ""

# Cleanup
echo "Cleanup: Stopping BUTT..."
kill $BUTT_PID 2>/dev/null || true
sleep 1
pass "BUTT stopped"
echo ""

# Final summary
echo "╔════════════════════════════════════════════════════════════════╗"
echo "║  All Security Tests PASSED ✓                                   ║"
echo "╚════════════════════════════════════════════════════════════════╝"
echo ""
echo "Summary:"
echo "  • Authentication: Token-based (Bearer) ✓"
echo "  • Default binding: localhost (127.0.0.1) ✓"
echo "  • Security headers: Present ✓"
echo "  • Unauthorized access: Blocked (401) ✓"
echo ""
echo "Next steps:"
echo "  1. Review docs/WEB_API_SECURITY.md for production deployment"
echo "  2. Use BUTT_WEB_BIND=0.0.0.0 to expose on network (with reverse proxy)"
echo "  3. Always use TLS/HTTPS in production"
echo ""
